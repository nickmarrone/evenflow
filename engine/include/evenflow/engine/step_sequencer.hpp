// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The step sequencer (SEQ-1 to SEQ-7): a kind of Modulator (modulator.hpp),
// bipolar, that puts out one value after another from a list of steps. Its
// settings, as the document holds them, and the output they make; it runs as a
// CvStepSequencer.

#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstdint>

namespace evenflow::engine {

// SEQ-4: the order it goes through its steps in.
enum class StepDirection : std::uint8_t {
    forward,
    backward,
    there_and_back, // the first and the last once each time round
    random_order,
};
inline constexpr std::array<SettingWord<StepDirection>, 4> step_direction_words{
    {{StepDirection::forward, "forward"},
     {StepDirection::backward, "backward"},
     {StepDirection::there_and_back, "there_and_back"},
     {StepDirection::random_order, "random"}}};

struct StepSequencer {
    // SEQ-1.
    static constexpr int max_steps = 64;
    static constexpr int default_steps = 8;
    // SEQ-2: steps a second, when it runs freely.
    static constexpr double min_rate_hz = 0.01;
    static constexpr double max_rate_hz = 40.0;
    static constexpr double default_rate_hz = 4.0;

    // SEQ-1: from -1 to +1. Only the first `count` are played and kept in the
    // document; the others are 0.
    std::array<double, max_steps> steps{};
    int count = default_steps;
    // SEQ-2, SEQ-3: the length of a step, in step with the transport, or a rate of
    // its own. Each is kept while the other is used.
    bool synced = true;
    LfoCycle length{.bars = 0, .note = 16};
    double rate_hz = default_rate_hz;
    StepDirection direction = StepDirection::forward;
    // SEQ-5, from 0 to 1: the part of each step spent going from the value before.
    double glide = 0.0;
    // SEQ-6, from 0 to 1: how much of each step's value is a random one instead.
    double randomness = 0.0;

    template <typename Self, typename Settings>
    static void describe(Self& sequencer, Settings& settings)
    {
        settings.numbers("steps", sequencer.steps, sequencer.count, -1.0, 1.0);
        settings.flag("synced", sequencer.synced, true);
        settings.word("length", sequencer.length, lfo_cycle_words);
        settings.number("rate_hz", sequencer.rate_hz, min_rate_hz, max_rate_hz);
        settings.word("direction", sequencer.direction, step_direction_words);
        settings.number("glide", sequencer.glide, 0.0, 1.0);
        settings.number("randomness", sequencer.randomness, 0.0, 1.0);
    }

    friend bool operator==(const StepSequencer&, const StepSequencer&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const StepSequencer& sequencer);

// The place in its list of the step it plays `played` steps after it started,
// counting from 0 (SEQ-4). `seed` picks a random order.
[[nodiscard]] int step_played(const StepSequencer& sequencer, std::uint64_t played,
                              std::uint64_t seed = 0) noexcept EVENFLOW_REALTIME;
// The same for anything with `count` steps, 1 or more. All have had their turn, there and back,
// after steps_in_a_round(), which in a random order is as many as there are.
[[nodiscard]] std::size_t step_played(StepDirection direction, std::size_t count,
                                      std::uint64_t played, std::uint64_t seed) noexcept
    EVENFLOW_REALTIME;
[[nodiscard]] constexpr std::size_t steps_in_a_round(StepDirection direction,
                                                     std::size_t count) noexcept
{
    return direction == StepDirection::there_and_back && count > 1 ? 2 * count - 2 : count;
}

// The output, from -1 to +1 and before Level and Bias, `into` the step it plays
// `played` steps after it started, `into` from 0 to below 1. It goes by nothing
// else, so it can be worked out for any time; its random values are the same in
// the same steps (SEQ-6). `seed` picks them: its Modulator's id.
[[nodiscard]] double step_output(const StepSequencer& sequencer, std::uint64_t played,
                                 double into, std::uint64_t seed = 0) noexcept EVENFLOW_REALTIME;

} // namespace evenflow::engine
