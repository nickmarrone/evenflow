// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// An envelope as it runs (ENV-1 to ENV-6): its output frame by frame, from 0 to 1,
// before the Modulator's Level and Bias (DestinationValues). What starts it and
// lets it go is its trigger's, worked out elsewhere (MOD-21, ENV-7).

#include <evenflow/engine/envelope.hpp>
#include <evenflow/engine/modulation_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstdint>
#include <span>

namespace evenflow::engine {

// Used by one thread at a time; trivially copyable.
class EnvelopePlayer {
public:
    // Where it is: waiting to be started, or in one of its stages (ENV-1).
    enum class Stage : std::uint8_t { idle, delay, attack, hold, decay, sustain, release };

    explicit EnvelopePlayer(const Envelope& envelope) noexcept;

    // Before the frames that `time` is for, at least one.
    void start_block(const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    // The output for the next frame, from 0 to 1.
    [[nodiscard]] double next() noexcept EVENFLOW_REALTIME;
    // The outputs for the next frames, as next() would give them.
    void run(std::span<double> outputs) noexcept EVENFLOW_REALTIME;

    // From the next frame: starts it, from where it is unless it is set to start
    // from 0 (ENV-5), with its peak scaled by `velocity`, from 0 to 1, as much as
    // the envelope says (ENV-6).
    void start(double velocity = 1.0) noexcept EVENFLOW_REALTIME;
    // From the next frame: lets it go, so that it falls to 0 from where it is. In
    // Once it plays on to its end all the same (ENV-4).
    void let_go() noexcept EVENFLOW_REALTIME;

    // As if it had not run before: a voice's copy, before its note starts it (VOX-1).
    void restart() noexcept EVENFLOW_REALTIME { running_ = {}; }

    // Runs on from the next frame with these settings, which modulation moves
    // (MOD-19). A stage that is now shorter than it has run ends.
    void change(const Envelope& envelope) noexcept EVENFLOW_REALTIME { envelope_ = envelope; }
    // The settings it runs with now.
    [[nodiscard]] const Envelope& envelope() const noexcept { return envelope_; }
    [[nodiscard]] Stage stage() const noexcept { return running_.stage; }

    // Goes on from where `previous` is, which has the settings from before an edit.
    void take_over_from(const EnvelopePlayer& previous) noexcept EVENFLOW_REALTIME
    {
        running_ = previous.running_;
    }

private:
    // Ends the stages whose time is over.
    void pass_stages() noexcept EVENFLOW_REALTIME;

    struct Running {
        Stage stage = Stage::idle;
        // How long it has been in its stage, in seconds.
        double elapsed = 0.0;
        // Where the stage started, and its output at the last frame.
        double from = 0.0;
        double value = 0.0;
        // Where the attack goes: 1, less for a soft note (ENV-6).
        double peak = 1.0;
    };

    // How long a stage lasts; one that waits for something, for ever.
    [[nodiscard]] double length(Stage stage) const noexcept EVENFLOW_REALTIME;
    // The stage that comes after this one.
    [[nodiscard]] Stage after(Stage stage) const noexcept EVENFLOW_REALTIME;
    // Where the stage ends.
    [[nodiscard]] double end(Stage stage) const noexcept EVENFLOW_REALTIME;
    // The output `done` of the way, from 0 to 1, through the stage it is in.
    [[nodiscard]] double at(double done) const noexcept EVENFLOW_REALTIME;

    Envelope envelope_;
    Running running_{};
    double seconds_per_frame_ = 0.0;
};

} // namespace evenflow::engine
