// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A random Modulator as it runs (RND-1 to RND-8): its output frame by frame, from -1
// to +1, before the Modulator's Level and Bias (DestinationValues).

#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulation_time.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/random_modulator.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

// Used by one thread at a time; trivially copyable.
class RandomPlayer {
public:
    // `seed` and the settings' sequence pick its random values.
    explicit RandomPlayer(const RandomModulator& random,
                          Tick ticks_per_bar = TimeSignature{}.ticks_per_bar(),
                          std::uint64_t seed = 0) noexcept;

    // Before the frames that `time` is for, at least one. What an edit or a jump
    // changed takes `ramp_frames` to come in (RND-7).
    void start_block(const ModulationTime& time, std::size_t ramp_frames) noexcept
        EVENFLOW_REALTIME;
    // The output for the next frame, from -1 to +1.
    [[nodiscard]] double next() noexcept EVENFLOW_REALTIME;
    // The outputs for the next frames, as next() would give them.
    void run(std::span<double> outputs) noexcept EVENFLOW_REALTIME;

    // Runs on from the next frame with these settings, which modulation moves
    // (MOD-19); its sequence stays the one it has.
    void change(const RandomModulator& random) noexcept EVENFLOW_REALTIME;

    // Starts from its first step again, when it runs freely. One that is synced
    // stays with the transport.
    void retrigger() noexcept EVENFLOW_REALTIME;

    // As if it had not run before: a voice's copy, as its note starts (VOX-1).
    // `note` picks the values of that note, so that each has its own.
    void restart(std::uint64_t note) noexcept EVENFLOW_REALTIME;

    // Goes on from where `previous` is, which has the settings from before an edit.
    void take_over_from(const RandomPlayer& previous) noexcept EVENFLOW_REALTIME;

private:
    // The two values a smooth motion is between, kept while it is.
    struct Between {
        std::uint64_t place = 0;
        bool known = false;
        double from = 0.0;
        double to = 0.0;
    };
    // Turbulence's drift and the three on top of it.
    static constexpr std::size_t layers = 4;

    struct Running {
        // How many steps it has played since it started, or since tick 0 when it is
        // synced, and how far it is into the one it plays.
        std::int64_t played = 0;
        double into = 0.0;
        bool started = false;
        // Wander's step, which goes by what came before it.
        bool walking = false;
        std::int64_t walk_step = 0;
        double walk_from = 0.0;
        double walk_to = 0.0;
        // The note a voice's copy plays.
        std::uint64_t note = 0;
        // The output, on its way from `left_at`, of which `leaving` is still there.
        double output = 0.0;
        double left_at = 0.0;
        GainRamp leaving{};
    };

    void follow(const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    void set_step() noexcept EVENFLOW_REALTIME;
    void wrap() noexcept EVENFLOW_REALTIME;
    // Lets the output go over from where it is to where it should be.
    void leave() noexcept EVENFLOW_REALTIME;
    // Wander stays at `value` for the rest of the step.
    void stand_at(double value) noexcept EVENFLOW_REALTIME;
    // Values of a kind of their own for each `kind`.
    [[nodiscard]] std::uint64_t series(std::uint64_t kind) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double drift(std::size_t layer) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double wander() noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double held() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double value() noexcept EVENFLOW_REALTIME;

    RandomModulator random_;
    std::uint64_t seed_ = 0;
    Tick ticks_per_bar_;
    Running running_{};
    std::array<Between, layers> between_{};
    // For the block: the part of a step a frame takes.
    double step_ = 0.0;
    ModulationTime time_{};
    std::size_t ramp_frames_ = 0;
};

} // namespace evenflow::engine
