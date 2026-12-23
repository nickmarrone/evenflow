// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/musical_time.hpp>

#include <cmath>

namespace evenflow::engine {

namespace {

// x / n rounded up, for n > 0 and any x.
constexpr std::int64_t divide_rounding_up(std::int64_t x, std::int64_t n) noexcept
{
    // Integer division truncates towards zero, which rounds negatives up.
    return x >= 0 ? (x + n - 1) / n : x / n;
}

} // namespace

Tempo Tempo::from_bpm(double bpm) noexcept
{
    // Clamp before rounding, so the conversion to an integer cannot overflow;
    // `!(a < b)` also catches NaN.
    if (!(bpm > min_hundredths_of_bpm / 100.0)) {
        return from_hundredths_of_bpm(min_hundredths_of_bpm);
    }
    if (bpm > max_hundredths_of_bpm / 100.0) {
        return from_hundredths_of_bpm(max_hundredths_of_bpm);
    }
    return from_hundredths_of_bpm(static_cast<std::int32_t>(std::lround(bpm * 100.0)));
}

// Both functions split large counts into whole multiples of the denominator
// (or numerator) first, so no intermediate product overflows 64 bits for any
// count of samples or ticks that fits in one.

TickPosition TickRate::advance(TickPosition from, std::int64_t samples) const noexcept
{
    // samples * numerator / denominator ticks, with samples = a * D + b:
    // a * D samples are exactly a * numerator ticks.
    const std::int64_t a = samples / denominator_;
    const std::int64_t b = samples % denominator_;
    const std::int64_t steps = from.fraction + b * numerator_;
    return TickPosition{.tick = from.tick + a * numerator_ + steps / denominator_,
                        .fraction = steps % denominator_};
}

TickPosition TickRate::before(Tick t, std::uint32_t samples) const noexcept
{
    const std::int64_t steps = std::int64_t{samples} * numerator_;
    const std::int64_t ticks = divide_rounding_up(steps, denominator_);
    return TickPosition{.tick = t - ticks, .fraction = ticks * denominator_ - steps};
}

std::int64_t TickRate::samples_until(TickPosition from, Tick t) const noexcept
{
    if (t <= from.tick) {
        return 0; // a position at or past tick t's start (fraction >= 0)
    }
    // The smallest k with from + k * numerator / denominator >= t, that is
    // k = ceil(((t - from.tick) * denominator - from.fraction) / numerator).
    // With t - from.tick = q * numerator + r, the q * numerator ticks take
    // exactly q * denominator samples.
    const std::int64_t ticks = t - from.tick;
    const std::int64_t q = ticks / numerator_;
    const std::int64_t r = ticks % numerator_;
    return q * denominator_ + divide_rounding_up(r * denominator_ - from.fraction, numerator_);
}

std::int64_t TickRate::samples_since(Tick t, TickPosition at) const noexcept
{
    if (t >= at.tick) {
        return 0; // the sample before, if any, was before tick t or is less than a tick ago
    }
    // The largest k with at - k * numerator / denominator >= t.
    const std::int64_t ticks = at.tick - t;
    const std::int64_t q = ticks / numerator_;
    const std::int64_t r = ticks % numerator_;
    return q * denominator_ + (r * denominator_ + at.fraction) / numerator_;
}

} // namespace evenflow::engine
