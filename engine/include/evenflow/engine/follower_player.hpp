// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A follower as it measures (FOL-2 to FOL-5): from the sound at its tap point,
// frame by frame, its output from 0 to 1, before the Modulator's Level and Bias
// and before its delay (DestinationValues). Each cut is a second-order Butterworth
// filter (12 dB per octave) in TPT form (Zavalishin, The Art of VA Filter Design),
// stable while its frequency moves. RMS is the mean square over a time constant of
// 10 ms. Rise and fall are each a one-pole smoother set by the time to 90 %.

#include <evenflow/engine/follower.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>

namespace evenflow::engine {

// Used by one thread at a time; trivially copyable.
class FollowerPlayer {
public:
    FollowerPlayer(const Follower& follower, double sample_rate) noexcept;

    // The output for the next frame of the sound, from 0 to 1.
    [[nodiscard]] double next(double left, double right) noexcept EVENFLOW_REALTIME;
    // As many frames of silence, as fast as one.
    void skip(std::size_t frames) noexcept EVENFLOW_REALTIME;

    // Runs on from the next frame with these settings, which modulation moves
    // (MOD-19).
    void change(const Follower& follower) noexcept EVENFLOW_REALTIME;
    // The settings it runs with now.
    [[nodiscard]] const Follower& follower() const noexcept { return follower_; }
    // Its output for the frame last measured, from 0 to 1.
    [[nodiscard]] double output() const noexcept { return output_; }

    // Goes on from where `previous` is.
    void take_over_from(const FollowerPlayer& previous) noexcept EVENFLOW_REALTIME;

private:
    struct Cut {
        double frequency = 0.0; // what g is for
        double g = 0.0;
        std::array<double, 2> s1{};
        std::array<double, 2> s2{};
    };
    void tune(Cut& cut, double frequency) noexcept EVENFLOW_REALTIME;
    void set_times() noexcept EVENFLOW_REALTIME;

    Follower follower_;
    double sample_rate_;
    double gain_ = 1.0;
    Cut low_cut_{};
    Cut high_cut_{};
    // The share of the way a frame goes: for the mean square, rising and falling.
    double mean_step_ = 0.0;
    double rise_step_ = 1.0;
    double fall_step_ = 1.0;
    std::array<double, 2> mean_square_{};
    double level_ = 0.0;
    double output_ = 0.0;
};

} // namespace evenflow::engine
