// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// An LFO as it runs: the output of its waveform (lfo.hpp), smoothed, at its Level
// and Bias, frame by frame (LFO-5, LFO-6, LFO-9).

#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// Used by one thread at a time; trivially copyable.
class LfoPlayer {
public:
    explicit LfoPlayer(const Lfo& lfo) noexcept : lfo_(lfo) {}

    // Before the frames of a block. What an edit changed takes `ramp_frames` to
    // come in.
    void start_block(double seconds_per_frame, std::size_t ramp_frames) noexcept
        EVENFLOW_REALTIME;
    // The output for the next frame, from -1 to +1.
    [[nodiscard]] double next() noexcept EVENFLOW_REALTIME;

    // Goes on from where `previous` is, which has the settings from before an edit.
    void take_over_from(const LfoPlayer& previous) noexcept EVENFLOW_REALTIME;

private:
    Lfo lfo_;
    // Where it is in its cycle, from 0 to 1, and how many it has ended.
    double phase_ = 0.0;
    std::uint64_t cycle_ = 0;
    bool started_ = false;
    double smoothed_ = 0.0;
    // Smoothed, and on its way there from `left_at_` after an edit of the waveform:
    // how much of that is still there. Hold keeps all of this as it is.
    double place_ = 0.0;
    double left_at_ = 0.0;
    GainRamp leaving_;
    GainRamp level_;
    GainRamp bias_;
    // For the block: the part of a cycle a frame takes, and the furthest Smooth
    // lets the output go in it.
    double step_ = 0.0;
    double furthest_ = 0.0;
};

} // namespace evenflow::engine
