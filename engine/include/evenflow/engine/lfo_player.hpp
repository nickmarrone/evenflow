// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// An LFO as it runs: the output of its waveform (lfo.hpp), smoothed, frame by frame
// (LFO-3, LFO-5, LFO-7 to LFO-9). The Modulator's Level and Bias come after
// (DestinationValues).

#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// What the LFOs run by over a run of frames: time, and the transport.
struct ModulationTime {
    double seconds_per_frame = 0.0;
    // At the transport's tempo, whether or not it plays.
    double ticks_per_frame = 0.0;
    // Where the transport is at the first frame: in whole ticks, and how far into
    // the next.
    Tick tick = 0;
    double into_tick = 0.0;
    bool playing = false;
    // Playing starts with the first frame.
    bool starts = false;
    // The Project's bar length, for a cycle counted in bars.
    Tick ticks_per_bar = TimeSignature{}.ticks_per_bar();
};

// Used by one thread at a time; trivially copyable.
class LfoPlayer {
public:
    // `seed` picks its random values (lfo_output()).
    explicit LfoPlayer(const Lfo& lfo, Tick ticks_per_bar = TimeSignature{}.ticks_per_bar(),
                       std::uint64_t seed = 0) noexcept;

    // Before the frames that `time` is for, at least one. What an edit changed
    // takes `ramp_frames` to come in.
    void start_block(const ModulationTime& time, std::size_t ramp_frames) noexcept
        EVENFLOW_REALTIME;
    // The output for the next frame, from -1 to +1.
    [[nodiscard]] double next() noexcept EVENFLOW_REALTIME;

    // Runs on from the next frame with these settings, which modulation moves
    // (MOD-19). Where its output is no longer the same, it goes over to the new one
    // in the ramp, as across an edit.
    void change(const Lfo& lfo) noexcept EVENFLOW_REALTIME;
    // The settings it runs with now.
    [[nodiscard]] const Lfo& lfo() const noexcept { return lfo_; }

    // Starts its cycle again, from its Phase (LFO-8). One that is synced stays with
    // the transport, and one that is held where it is.
    void retrigger() noexcept EVENFLOW_REALTIME;

    // As if it had not run before: a voice's copy, as its note starts (VOX-1).
    void restart() noexcept EVENFLOW_REALTIME { running_ = {}; }

    // Goes on from where `previous` is, which has the settings from before an edit.
    void take_over_from(const LfoPlayer& previous) noexcept EVENFLOW_REALTIME;

private:
    // What goes on across an edit. Hold keeps all but the last two as they are.
    struct Running {
        // Where it is, its Phase not counted in: in its cycle, from 0 to 1, and how
        // many cycles it has ended; a synced one, since tick 0.
        double phase = 0.0;
        std::int64_t cycle = 0;
        bool started = false;
        double smoothed = 0.0;
        // The output before Level and Bias: smoothed, and on its way there from
        // `left_at`, of which `leaving` is still there.
        double output = 0.0;
        double left_at = 0.0;
        GainRamp leaving{};
    };

    [[nodiscard]] bool held() const noexcept EVENFLOW_REALTIME
    {
        return lfo_.hold && running_.started;
    }
    // Goes to where the transport is.
    void follow(const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    // Carries whole cycles over from the phase.
    void wrap() noexcept EVENFLOW_REALTIME;
    // From the next block on, the output goes over from where it is to where it
    // should be.
    void leave() noexcept EVENFLOW_REALTIME;
    // The step and how far Smooth lets it go, for the settings and the block.
    void set_steps() noexcept EVENFLOW_REALTIME;

    Lfo lfo_;
    std::uint64_t seed_ = 0;
    Tick ticks_per_bar_;
    double cycle_ticks_;
    // Its Phase, as a part of a cycle.
    double offset_;
    Running running_;
    // For the block: the part of a cycle a frame takes, and the furthest Smooth
    // lets the output go in it.
    double step_ = 0.0;
    double furthest_ = 0.0;
    ModulationTime time_{};
    std::size_t ramp_frames_ = 0;
};

} // namespace evenflow::engine
