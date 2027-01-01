// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A delay whose length moves, read between its samples (CHO-1, FLA-1, FLA-2), and what the
// effects made of it share.

#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace evenflow::engine {

// Six points about each place between two samples, weighed for the least error up to 0.6 of the
// highest frequency there is: 0.4 dB at 15 kHz at 48 kHz (FLA-2). At no frequency is it louder
// by more than 1 %, so that a loop of 98 % dies away.
class BetweenSamples {
public:
    static constexpr std::size_t points = 6;
    // The shortest delay that can be read, in frames.
    static constexpr double shortest = 2.0;

    BetweenSamples(); // UI thread

    // What to weigh the points around a place with that is `fraction` past a sample.
    [[nodiscard]] std::array<double, points> weights(double fraction) const noexcept
        EVENFLOW_REALTIME;

private:
    static constexpr std::size_t places = 64;
    std::array<std::array<double, points>, places + 1> table_{};
};

// One side of the sound.
class SweptDelay {
public:
    // UI thread: for a delay of at most `frames`.
    explicit SweptDelay(double frames);

    // Audio thread. Takes a sample in; the delays count from it.
    void put(double sample) noexcept EVENFLOW_REALTIME;
    // `frames` ago, held to what it can be.
    [[nodiscard]] double ago(double frames, const BetweenSamples& between) const noexcept
        EVENFLOW_REALTIME;
    void reset() noexcept EVENFLOW_REALTIME;

private:
    std::vector<double> ring_;
    std::size_t mask_;
    std::size_t last_ = 0;
    double longest_;
};

// A value that goes over to another without a jump, whatever moves it: a waveform of an LFO
// with edges, or the hand.
class Gliding {
public:
    explicit Gliding(double sample_rate) noexcept
        : step_(1.0 - std::exp(-1.0 / (0.005 * sample_rate)))
    {
    }
    [[nodiscard]] double next(double wanted) noexcept EVENFLOW_REALTIME
    {
        value_ = started_ ? value_ + step_ * (wanted - value_) : wanted;
        started_ = true;
        return value_;
    }
    void reset() noexcept EVENFLOW_REALTIME { started_ = false; }

private:
    double step_;
    double value_ = 0.0;
    bool started_ = false;
};

// Whether something may still come out of an effect with a memory of `frames` (FX-5).
class Lingering {
public:
    Lingering(double sample_rate, std::size_t frames) noexcept
        : forget_(std::pow(10.0, -3.0 / (0.1 * sample_rate))), frames_(frames), quiet_(frames)
    {
    }
    void hear(double in_left, double in_right, double wet_left,
              double wet_right) noexcept EVENFLOW_REALTIME
    {
        quiet_ = in_left == 0.0 && in_right == 0.0 ? std::min(quiet_ + 1, frames_) : 0;
        loud_ = std::max({std::abs(wet_left), std::abs(wet_right), loud_ * forget_});
    }
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME
    {
        return quiet_ < frames_ || loud_ > 1.0e-6;
    }
    void reset() noexcept EVENFLOW_REALTIME
    {
        quiet_ = frames_;
        loud_ = 0.0;
    }

private:
    double forget_;
    std::size_t frames_;
    std::size_t quiet_;
    double loud_ = 0.0; // falls slowly
};

} // namespace evenflow::engine
