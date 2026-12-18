// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/step_sequencer.hpp>

#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace evenflow::engine {
namespace {

// What picks a random order, apart from the random values themselves.
constexpr std::uint64_t order_series = 0x6f72646572U;

// The value of the step played `played` steps after the start, randomness and all.
double value_of(const StepSequencer& sequencer, std::uint64_t played,
                std::uint64_t seed) noexcept EVENFLOW_REALTIME
{
    const double own =
        sequencer.steps[static_cast<std::size_t>(step_played(sequencer, played, seed))];
    if (sequencer.randomness <= 0.0) {
        return own;
    }
    return own + sequencer.randomness * (random_value(seed, played) - own);
}

} // namespace

void check_settings(const StepSequencer& sequencer)
{
    const detail::SettingLimits limits([](std::string_view, const std::string& message) {
        throw std::invalid_argument("Project: " + message);
    });
    StepSequencer::describe(sequencer, limits);
}

int step_played(const StepSequencer& sequencer, std::uint64_t played,
                std::uint64_t seed) noexcept EVENFLOW_REALTIME
{
    const auto count = static_cast<std::uint64_t>(std::clamp(sequencer.count, 1,
                                                             StepSequencer::max_steps));
    switch (sequencer.direction) {
    case StepDirection::forward: break;
    case StepDirection::backward: return static_cast<int>(count - 1 - played % count);
    case StepDirection::there_and_back: {
        if (count == 1) {
            return 0;
        }
        const std::uint64_t round = 2 * count - 2;
        const std::uint64_t place = played % round;
        return static_cast<int>(place < count ? place : round - place);
    }
    case StepDirection::random_order: {
        const double chance = 0.5 * (random_value(seed ^ order_series, played) + 1.0);
        return std::min(static_cast<int>(chance * static_cast<double>(count)),
                        static_cast<int>(count) - 1);
    }
    }
    return static_cast<int>(played % count);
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
