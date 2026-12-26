// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/step_sequencer.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSetting, StepSequencerSetting::count> step_sequencer_settings{{
    detail::level_setting,
    detail::bias_setting,
    {.key = "rate_hz",
     .name = "Rate",
     .min = StepSequencer::min_rate_hz,
     .max = StepSequencer::max_rate_hz,
     .initial = StepSequencer::default_rate_hz,
     .unit = "Hz",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "synced", .name = "Sync", .type = EffectSetting::Type::flag, .initial = 1.0},
    detail::cycle_setting("length", "Length", 7.0), // 1/16
    {.key = "direction",
     .name = "Direction",
     .type = EffectSetting::Type::list,
     .max = detail::last_of(detail::direction_choices.size()),
     .choices = detail::direction_choices},
    {.key = "glide", .name = "Glide", .max = 1.0, .decimals = 2, .share = true},
    {.key = "randomness", .name = "Randomness", .max = 1.0, .decimals = 2, .share = true},
    {.key = "gate_length",
     .name = "Gate Length",
     .max = StepSequencer::max_gate_length,
     .initial = 1.0,
     .decimals = 2,
     .share = true},
    {.key = "trigger_s",
     .name = "Trigger",
     .min = StepSequencer::min_trigger,
     .max = StepSequencer::max_trigger,
     .initial = 0.005,
     .unit = "s",
     .decimals = 3},
    {.key = "semitones", .name = "Semitones", .type = EffectSetting::Type::flag},
    detail::starting_gate,
}};

} // namespace
namespace {

// What picks a random order, apart from the random values themselves.
constexpr std::uint64_t order_series = 0x6f72646572U;

// The value of the step played `played` steps after the start, randomness and all.
double value_of(const StepSequencer& sequencer, std::uint64_t played,
                std::uint64_t seed) noexcept EVENFLOW_REALTIME
{
    const double own =
        sequencer.steps[static_cast<std::size_t>(step_played(sequencer, played, seed))];
    const double value =
        sequencer.randomness > 0.0
            ? own + sequencer.randomness * (random_value(seed, played) - own)
            : own;
    constexpr double semitones = StepSequencer::semitones_each_way;
    return sequencer.semitones ? std::round(value * semitones) / semitones : value;
}

} // namespace

void check_settings(const StepSequencer& sequencer)
{
    detail::check_for_project(sequencer);
}

std::span<const EffectSetting> StepSequencer::settings() const noexcept EVENFLOW_REALTIME
{
    return step_sequencer_settings;
}

int step_played(const StepSequencer& sequencer, std::uint64_t played,
                std::uint64_t seed) noexcept EVENFLOW_REALTIME
{
    const auto count =
        static_cast<std::size_t>(std::clamp(sequencer.count, 1, StepSequencer::max_steps));
    return static_cast<int>(step_played(sequencer.direction, count, played, seed));
}

std::size_t step_played(StepDirection direction, std::size_t count, std::uint64_t played,
                        std::uint64_t seed) noexcept EVENFLOW_REALTIME
{
    const std::size_t place = played % steps_in_a_round(direction, count);
    switch (direction) {
    case StepDirection::forward: break;
    case StepDirection::backward: return count - 1 - place;
    case StepDirection::there_and_back: return place < count ? place : 2 * count - 2 - place;
    case StepDirection::random_order: {
        const double chance = 0.5 * (random_value(seed ^ order_series, played) + 1.0);
        return std::min(static_cast<std::size_t>(chance * static_cast<double>(count)), count - 1);
    }
    }
    return place;
}

double step_output(const StepSequencer& sequencer, std::uint64_t played, double into,
                   std::uint64_t seed) noexcept EVENFLOW_REALTIME
{
    const double value = value_of(sequencer, played, seed);
    // The very first step has nothing before it to come from.
    if (played == 0 || !(into < sequencer.glide)) {
        return value;
    }
    const double before = value_of(sequencer, played - 1, seed);
    return before + (value - before) * into / sequencer.glide;
}

} // namespace evenflow::engine
