// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/random_modulator.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, random_algorithm_words.size()> algorithm_choices{{
    {.word = "drift", .name = "Drift"},
    {.word = "wander", .name = "Wander"},
    {.word = "turbulence", .name = "Turbulence"},
    {.word = "hold", .name = "Hold"},
    {.word = "bell", .name = "Bell"},
    {.word = "shuffle", .name = "Shuffle"},
    {.word = "loop", .name = "Loop"},
    {.word = "bursts", .name = "Bursts"},
    {.word = "chaos", .name = "Chaos"},
}};

constexpr std::array<EffectSetting, RandomSetting::count> random_settings{{
    detail::level_setting,
    detail::bias_setting,
    {.key = "algorithm",
     .name = "Algorithm",
     .type = EffectSetting::Type::list,
     .max = detail::last_of(algorithm_choices.size()),
     .choices = algorithm_choices},
    {.key = "rate_hz",
     .name = "Rate",
     .min = RandomModulator::min_rate_hz,
     .max = RandomModulator::max_rate_hz,
     .initial = RandomModulator::default_rate_hz,
     .unit = "Hz",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "synced", .name = "Sync", .type = EffectSetting::Type::flag, .initial = 1.0},
    detail::cycle_setting("length", "Length", 16.0), // 1/2
    {.key = "glide", .name = "Glide", .max = 1.0, .decimals = 2, .share = true},
    {.key = "step_size",
     .name = "Step Size",
     .min = RandomModulator::min_step_size,
     .max = 1.0,
     .initial = RandomModulator::default_step_size,
     .decimals = 2},
    {.key = "values",
     .name = "Values",
     .min = 1.0,
     .max = static_cast<double>(RandomModulator::max_values),
     .initial = 8.0,
     .decimals = 0},
    {.key = "change", .name = "Change", .max = 1.0, .decimals = 2, .share = true},
    {.key = "density",
     .name = "Density",
     .max = 1.0,
     .initial = 0.25,
     .decimals = 2,
     .share = true},
    detail::starting_gate,
}};

} // namespace

void check_settings(const RandomModulator& random)
{
    detail::check_for_project(random);
}

std::span<const EffectSetting> RandomModulator::settings() const noexcept EVENFLOW_REALTIME
{
    return random_settings;
}

} // namespace evenflow::engine
