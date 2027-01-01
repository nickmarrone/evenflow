// SPDX-License-Identifier: AGPL-3.0-or-later

#include "look_ahead_delay.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

LookAheadDelay::LookAheadDelay(double sample_rate, std::span<const double> milliseconds,
                               double place, std::size_t fade_frames)
    : sample_rate_(sample_rate), milliseconds_(milliseconds), fade_frames_(fade_frames)
{
    std::size_t longest_one = 0;
    for (std::size_t n = 0; n < milliseconds.size(); ++n) {
        longest_one = std::max(longest_one, frames_of(static_cast<double>(n)));
    }
    ring_.assign(longest_one + 1, Frame{});
    quiet_ = ring_.size();
    latency_ = frames_of(place);
}

std::size_t LookAheadDelay::frames_of(double place) const noexcept EVENFLOW_REALTIME
{
    const double index =
        std::clamp(std::round(place), 0.0, static_cast<double>(milliseconds_.size() - 1));
    const double ms = milliseconds_[static_cast<std::size_t>(index)];
    return static_cast<std::size_t>(std::llround(ms * 1.0e-3 * sample_rate_));
}

void LookAheadDelay::aim(double place) noexcept EVENFLOW_REALTIME
{
    const std::size_t wanted = frames_of(place);
    if (fade_left_ == 0 && wanted != latency_) { // one at a time
        former_ = latency_;
        fade_left_ = started_ ? fade_frames_ : 0;
        latency_ = wanted;
    }
    started_ = true;
}

std::size_t LookAheadDelay::longest() const noexcept EVENFLOW_REALTIME
{
    return fade_left_ != 0 ? std::max(former_, latency_) : latency_;
}

LookAheadDelay::Frame LookAheadDelay::next(const Frame& in) noexcept EVENFLOW_REALTIME
{
    const std::size_t size = ring_.size();
    quiet_ = in[0] == 0.0 && in[1] == 0.0 ? std::min(quiet_ + 1, size) : 0;
    const std::size_t at = write_;
    ring_[at] = in;
    write_ = at + 1 == size ? 0 : at + 1;
    const auto ago = [&](std::size_t frames) noexcept EVENFLOW_REALTIME -> const Frame& {
        return ring_[at >= frames ? at - frames : at + size - frames];
    };
    const Frame& now = ago(latency_);
    if (fade_left_ == 0) {
        return now;
    }
    --fade_left_;
    const double share = static_cast<double>(fade_left_) / static_cast<double>(fade_frames_);
    const Frame& former = ago(former_);
    return {now[0] + share * (former[0] - now[0]), now[1] + share * (former[1] - now[1])};
}

void LookAheadDelay::skip(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    fade_left_ -= std::min(fade_left_, frames);
    for (std::size_t n = 0; n < frames && quiet_ < ring_.size(); ++n) {
        (void)next({});
    }
}

void LookAheadDelay::reset() noexcept EVENFLOW_REALTIME
{
    std::ranges::fill(ring_, Frame{});
    write_ = 0;
    quiet_ = ring_.size();
    fade_left_ = 0;
    started_ = false;
}

} // namespace evenflow::engine
