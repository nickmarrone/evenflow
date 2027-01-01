// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Where a phaser's notches lie (PHA-2). A chain of 2 m equal stages, each of which turns the
// phase by a quarter at a frequency f, has its notches at f * tan((2 k - 1) pi / 4 m). Made
// digital, equal stages would have them too low, the more so the higher. So each pair of stages
// is an all-pass filter of the second order with a frequency and a damping of its own, found
// for the notches to lie where they belong, up to 20 kHz.

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <vector>

namespace evenflow::engine {

class PhaserNotches {
public:
    static constexpr std::size_t most_pairs = PhaserSetting::most_pairs;
    static constexpr double lowest_hz = 20.0; // `octaves` are counted from it
    static constexpr double most_octaves = 10.0;

    struct Pairs {
        std::array<double, most_pairs> pitch{};   // tan(pi f / rate)
        std::array<double, most_pairs> damping{}; // 2 for two equal stages
    };

    explicit PhaserNotches(double sample_rate); // UI thread

    // For `pairs` pairs of stages about a frequency so many octaves above the lowest.
    [[nodiscard]] Pairs at(std::size_t pairs, double octaves) const noexcept EVENFLOW_REALTIME;

private:
    static constexpr std::size_t per_octave = 24;
    static constexpr std::size_t places = 10 * per_octave;
    std::array<std::vector<Pairs>, most_pairs> tables_{};
};

} // namespace evenflow::engine
