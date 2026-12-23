// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A step sequencer as it runs (SEQ-2 to SEQ-6): its output frame by frame, from -1
// to +1, before the Modulator's Level and Bias (DestinationValues).

#include <evenflow/engine/modulation_time.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/step_sequencer.hpp>

#include <cstdint>
#include <span>

namespace evenflow::engine {

// Used by one thread at a time; trivially copyable.
class StepSequencerPlayer {
public:
    // `seed` picks its random values (step_output()).
    explicit StepSequencerPlayer(const StepSequencer& sequencer,
                                 Tick ticks_per_bar = TimeSignature{}.ticks_per_bar(),
                                 std::uint64_t seed = 0) noexcept;

    // Before the frames that `time` is for, at least one.
    void start_block(const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    // The output for the next frame, from -1 to +1.
    [[nodiscard]] double next() noexcept EVENFLOW_REALTIME;
    // The same for as many frames as `outputs` has.
    void run(std::span<double> outputs) noexcept EVENFLOW_REALTIME;

    // Runs on from the next frame with these settings, which modulation moves
    // (MOD-19).
    void change(const StepSequencer& sequencer) noexcept EVENFLOW_REALTIME;
    // The settings it runs with now.
    [[nodiscard]] const StepSequencer& sequencer() const noexcept { return sequencer_; }

    // Starts from its first step again, when it runs freely (SEQ-3). One that is
    // synced stays with the transport.
    void retrigger() noexcept EVENFLOW_REALTIME;

    // As if it had not run before: a voice's copy, as its note starts (VOX-1).
    void restart() noexcept EVENFLOW_REALTIME { running_ = {}; }

    // Goes on from where `previous` is.
    void take_over_from(const StepSequencerPlayer& previous) noexcept EVENFLOW_REALTIME
    {
        running_ = previous.running_;
    }

private:
    struct Running {
        // How many steps it has played since it started, or since tick 0 when it
        // is synced, and how far it is into the one it plays.
        std::int64_t played = 0;
        double into = 0.0;
    };

    // Goes to where the transport is.
    void follow(const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    void set_step() noexcept EVENFLOW_REALTIME;

    StepSequencer sequencer_;
    std::uint64_t seed_ = 0;
    Tick ticks_per_bar_;
    Running running_{};
    // For the block: the part of a step a frame takes.
    double step_ = 0.0;
    ModulationTime time_{};
};

} // namespace evenflow::engine
