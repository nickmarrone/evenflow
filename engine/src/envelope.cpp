// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/envelope.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, envelope_mode_words.size()> mode_choices{{
    {.word = "ad", .name = "AD"},
    {.word = "ar", .name = "AR"},
    {.word = "asr", .name = "ASR"},
    {.word = "adsr", .name = "ADSR"},
    {.word = "dahdsr", .name = "DAHDSR"},
}};

constexpr EffectSetting envelope_curve(std::string_view key, std::string_view name,
                                       double initial) noexcept
{
    return {.key = key,
            .name = name,
            .min = -Envelope::max_curve,
            .max = Envelope::max_curve,
            .initial = initial,
            .decimals = 2};
}

constexpr std::array<EffectSetting, EnvelopeSetting::count> envelope_settings{{
    detail::level_setting,
    detail::bias_setting,
    detail::time_setting("delay_s", "Delay", Envelope::max_seconds, 0.0),
    detail::time_setting("attack_s", "Attack", Envelope::max_seconds, 0.005),
    detail::time_setting("hold_s", "Hold", Envelope::max_seconds, 0.0),
    detail::time_setting("decay_s", "Decay", Envelope::max_seconds, 0.3),
    {.key = "sustain", .name = "Sustain", .max = 1.0, .initial = 0.7, .decimals = 2, .share = true},
    detail::time_setting("release_s", "Release", Envelope::max_seconds, 0.2),
    envelope_curve("attack_curve", "Attack Curve", 0.0),
    envelope_curve("decay_curve", "Decay Curve", 0.5),
    envelope_curve("release_curve", "Release Curve", 0.5),
    {.key = "mode",
     .name = "Mode",
     .type = EffectSetting::Type::list,
     .max = detail::last_of(mode_choices.size()),
     .initial = 3.0, // ADSR
     .choices = mode_choices},
    {.key = "loop", .name = "Loop", .type = EffectSetting::Type::flag},
    {.key = "from_zero", .name = "From Zero", .type = EffectSetting::Type::flag},
    {.key = "velocity", .name = "Velocity", .max = 1.0, .decimals = 2, .share = true},
    {.key = "legato", .name = "Legato", .type = EffectSetting::Type::flag},
    detail::starting_gate,
    {.key = "gate_velocity",
     .name = "Gate Velocity",
     .max = cv_gate_volts,
     .unit = "V",
     .decimals = 1,
     .volts = true},
}};

} // namespace

void check_settings(const Envelope& envelope)
{
    detail::check_for_project(envelope);
}

std::span<const EffectSetting> Envelope::settings() const noexcept EVENFLOW_REALTIME
{
    return envelope_settings;
}

} // namespace evenflow::engine
