// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstdint>
#include <string_view>

namespace evenflow::engine {

// Which side of Main's crossfader a track, Group or Return is on (XFD-1).
enum class CrossfadeSide : std::uint8_t { none, a, b };

// How the sides change places along the way (XFD-2).
enum class CrossfadeCurve : std::uint8_t {
    even_power, // in the middle both are 3 dB down
    straight,   // 6 dB
    cut,        // both are full until the last of the way
};

struct CrossfadeCurveWord {
    CrossfadeCurve value{};
    std::string_view word;
};
inline constexpr std::array crossfade_curve_words{
    CrossfadeCurveWord{CrossfadeCurve::even_power, "even_power"},
    CrossfadeCurveWord{CrossfadeCurve::straight, "straight"},
    CrossfadeCurveWord{CrossfadeCurve::cut, "cut"},
};

// Main's (XFD-1).
struct Crossfader {
    static constexpr double at_a = -1.0;
    static constexpr double at_b = 1.0;
    // The part of the way at its end in which Cut goes down.
    static constexpr double cut_part = 0.05;

    double position = 0.0;
    CrossfadeCurve curve = CrossfadeCurve::even_power;

    friend bool operator==(const Crossfader&, const Crossfader&) = default;
};

struct CrossfadeGains {
    double a = 1.0;
    double b = 1.0;
};
// The gain of each side at a position, clamped; exactly 1 and 0 at the ends.
[[nodiscard]] CrossfadeGains crossfade_gains(CrossfadeCurve curve, double position) noexcept
    EVENFLOW_REALTIME;

} // namespace evenflow::engine
