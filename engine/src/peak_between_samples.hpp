// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// How high a sound goes between its samples (LIM-2): three points between each two, worked out
// with a windowed sinc, and through each three points a parabola, whose top is taken. Of a
// sine up to 20 kHz at 44.1 kHz that is right within some hundredths of a decibel.

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>

namespace evenflow::engine {

class PeakBetweenSamples {
public:
    static constexpr std::size_t taps = 32;
    // How many frames late next() tells of a sample.
    static constexpr std::size_t delay = taps / 2 + 1;

    PeakBetweenSamples() noexcept;

    // Takes a sample in, and gives the largest of the sound from the sample before the one
    // `delay` frames ago to the one after it.
    [[nodiscard]] double next(double in) noexcept EVENFLOW_REALTIME;
    void reset() noexcept EVENFLOW_REALTIME;

private:
    static constexpr std::size_t points = 3;
    // One more than there are points, which is always 0: two pairs, or one vector.
    static constexpr std::size_t lanes = points + 1;
    // Of the oldest sample first, those of one sample side by side.
    alignas(32) std::array<std::array<double, lanes>, taps> weights_{};
    // Twice over, so that the last ones always lie in a row.
    std::array<double, 2 * taps> last_{};
    std::size_t write_ = 0;
    double before_ = 0.0; // the two points before
    double middle_ = 0.0;
    double former_ = 0.0; // of the sample before
};

} // namespace evenflow::engine
