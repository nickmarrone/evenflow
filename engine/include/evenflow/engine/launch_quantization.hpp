// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>

#include <cstdint>

namespace evenflow::engine {

// The lengths launch quantization can count in (TR-10): none, a number of
// bars of the Project's time signature, or a note value.
enum class QuantizationGrid : std::uint8_t {
    none,
    eight_bars,
    four_bars,
    two_bars,
    one_bar,
    half_note,
    quarter_note,
    eighth_note,
    sixteenth_note,
    thirty_second_note,
};

// When a launch takes effect (TR-10): on the next boundary of a grid counted
// from tick 0 (TR-12), straight or as a triplet (three in the time of two),
// or at once for None. The default is one bar.
struct LaunchQuantization {
    QuantizationGrid grid = QuantizationGrid::one_bar;
    bool triplet = false; // ignored for None

    [[nodiscard]] static constexpr LaunchQuantization none() noexcept
    {
        return {.grid = QuantizationGrid::none, .triplet = false};
    }

    // The ticks from one boundary to the next, with bars `ticks_per_bar` long
    // (> 0, a whole number of 1/16 notes, as every time signature's bar is);
    // 0 for None. Triplets are exact: every step divides by 3 (ADR 0006).
    [[nodiscard]] constexpr Tick step(Tick ticks_per_bar) const noexcept
    {
        Tick straight = 0;
        switch (grid) {
        case QuantizationGrid::none: return 0;
        case QuantizationGrid::eight_bars: straight = 8 * ticks_per_bar; break;
        case QuantizationGrid::four_bars: straight = 4 * ticks_per_bar; break;
        case QuantizationGrid::two_bars: straight = 2 * ticks_per_bar; break;
        case QuantizationGrid::one_bar: straight = ticks_per_bar; break;
        case QuantizationGrid::half_note: straight = 2 * ticks_per_quarter_note; break;
        case QuantizationGrid::quarter_note: straight = ticks_per_quarter_note; break;
        case QuantizationGrid::eighth_note: straight = ticks_per_quarter_note / 2; break;
        case QuantizationGrid::sixteenth_note: straight = ticks_per_quarter_note / 4; break;
        case QuantizationGrid::thirty_second_note: straight = ticks_per_quarter_note / 8; break;
        }
        return triplet ? straight * 2 / 3 : straight;
    }

    friend constexpr bool operator==(const LaunchQuantization& a,
                                     const LaunchQuantization& b) noexcept
    {
        // Every None is the same None, triplet or not.
        return a.grid == b.grid && (a.grid == QuantizationGrid::none || a.triplet == b.triplet);
    }
};

// Every step is a whole number of 1/32 notes, so its triplet is exact.
static_assert(ticks_per_quarter_note % 8 == 0 && ticks_per_quarter_note / 8 % 3 == 0);

// The first boundary at or after tick t (>= 0) when boundaries fall every
// `step` ticks from tick 0 (TR-12): t itself if it is on one, or if `step` is
// 0 (None).
[[nodiscard]] constexpr Tick next_launch_boundary(Tick t, Tick step) noexcept
{
    if (step <= 0) {
        return t;
    }
    return (t + step - 1) / step * step;
}
// The same for the boundaries of `quantization`, counted as `meter`'s bars are (TR-13).
[[nodiscard]] constexpr Tick next_launch_boundary(Tick t, const LaunchQuantization& quantization,
                                                  const Meter& meter) noexcept
{
    return meter.origin
           + next_launch_boundary(t - meter.origin,
                                  quantization.step(meter.signature.ticks_per_bar()));
}

} // namespace evenflow::engine
