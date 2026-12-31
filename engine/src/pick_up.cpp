// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/pick_up.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

std::optional<double> PickUp::move(PickUpMode mode, double position,
                                   double value) noexcept EVENFLOW_REALTIME
{
    constexpr double one_step = 1.0 / 127.0;
    constexpr double nothing = 1e-6;
    const std::optional<double> before = at_;
    at_ = position;
    if (std::abs(value - put_) > nothing) {
        holds_ = false; // something else has moved it
    }
    // From outside it comes in without a jump.
    const auto put = [this, value](double to) noexcept EVENFLOW_REALTIME {
        put_ = std::clamp(to, std::min(0.0, value), std::max(1.0, value));
        holds_ = true;
        waits_ = false;
        return std::optional{put_};
    };
    switch (mode) {
    case PickUpMode::jump:
        put_ = position;
        holds_ = true;
        waits_ = false;
        return position;
    case PickUpMode::wait: {
        const bool passes = before && (*before - value) * (position - value) <= 0.0;
        if (holds_ || passes || std::abs(position - value) <= one_step + nothing) {
            return put(position);
        }
        waits_ = true;
        return std::nullopt;
    }
    case PickUpMode::scale: {
        waits_ = false;
        const double moved = before ? position - *before : 0.0;
        if (moved == 0.0) {
            return std::nullopt;
        }
        const double most = most_scale * std::abs(moved);
        if (moved > 0.0) {
            return put(value + std::clamp((1.0 - value) * moved / (1.0 - *before), -most, most));
        }
        return put(value - std::clamp(value * -moved / *before, -most, most));
    }
    }
    return std::nullopt;
}

int steps_of(StepCoding coding, std::uint8_t value) noexcept EVENFLOW_REALTIME
{
    switch (coding) {
    case StepCoding::twos_complement:
        return value < 64 ? value : value - 128;
    case StepCoding::sign_and_size:
        return value < 64 ? value : 64 - value;
    case StepCoding::around_64:
        return value - 64;
    }
    return 0;
}

void StepCodingFinder::hear(std::uint8_t value) noexcept EVENFLOW_REALTIME
{
    low_ = low_ || (value >= 1 && value <= 32);
    below_ = below_ || (value > 32 && value < 64);
    above_ = above_ || (value > 64 && value <= 96);
    high_ = high_ || value > 96;
}

std::optional<StepCoding> StepCodingFinder::found() const noexcept EVENFLOW_REALTIME
{
    const bool twos_complement = !below_ && !above_;
    const bool sign_and_size = !below_ && !high_;
    const bool around_64 = !low_ && !high_;
    if (int{twos_complement} + int{sign_and_size} + int{around_64} != 1) {
        return std::nullopt;
    }
    return twos_complement ? StepCoding::twos_complement
           : sign_and_size ? StepCoding::sign_and_size
                           : StepCoding::around_64;
}

} // namespace evenflow::engine
