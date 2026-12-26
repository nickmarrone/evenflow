// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/follower.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, follower_detect_words.size()> detect_choices{{
    {.word = "peak", .name = "Peak"},
    {.word = "rms", .name = "RMS"},
}};

constexpr std::array<EffectSettingChoice, follower_scale_words.size()> scale_choices{{
    {.word = "linear", .name = "Linear"},
    {.word = "decibels", .name = "Decibels"},
}};

constexpr auto delay_choices = [] {
    std::array<EffectSettingChoice, follower_delay_words.size()> choices{};
    for (std::size_t n = 0; n < choices.size(); ++n) {
        choices[n] = detail::cycle_choices[n];
    }
    return choices;
}();

constexpr EffectSetting cut_frequency(std::string_view key, std::string_view name,
                                      double initial) noexcept
{
    return {.key = key,
            .name = name,
            .min = Follower::min_cut_hz,
            .max = Follower::max_cut_hz,
            .initial = initial,
            .unit = "Hz",
            .curve = EffectSetting::Curve::logarithmic};
}

constexpr EffectSetting follower_level(std::string_view key, std::string_view name,
                                       double initial) noexcept
{
    return {.key = key,
            .name = name,
            .min = Follower::min_level_db,
            .max = Follower::max_level_db,
            .initial = initial,
            .unit = "dB",
            .decimals = 1};
}

constexpr std::array<EffectSetting, FollowerSetting::count> follower_settings{{
    detail::level_setting,
    detail::bias_setting,
    {.key = "gain_db",
     .name = "Gain",
     .min = Follower::min_gain_db,
     .max = Follower::max_gain_db,
     .unit = "dB",
     .decimals = 1},
    {.key = "low_cut", .name = "Low Cut", .type = EffectSetting::Type::flag},
    cut_frequency("low_cut_hz", "Low Cut Frequency", Follower{}.low_cut_hz),
    {.key = "high_cut", .name = "High Cut", .type = EffectSetting::Type::flag},
    cut_frequency("high_cut_hz", "High Cut Frequency", Follower{}.high_cut_hz),
    {.key = "detect",
     .name = "Detect",
     .type = EffectSetting::Type::list,
     .max = detail::last_of(detect_choices.size()),
     .choices = detect_choices},
    detail::time_setting("rise_s", "Rise", Follower::max_time_s, Follower{}.rise_s),
    detail::time_setting("fall_s", "Fall", Follower::max_time_s, Follower{}.fall_s),
    {.key = "scale",
     .name = "Scale",
     .type = EffectSetting::Type::list,
     .max = detail::last_of(scale_choices.size()),
     .choices = scale_choices},
    follower_level("floor_db", "Floor", Follower{}.floor_db),
    follower_level("ceiling_db", "Ceiling", Follower{}.ceiling_db),
    {.key = "delay_synced", .name = "Delay Sync", .type = EffectSetting::Type::flag},
    {.key = "delay_s",
     .name = "Delay",
     .max = Follower::max_delay_s,
     .unit = "s",
     .decimals = 3,
     .curve = EffectSetting::Curve::cubic},
    {.key = "delay_note",
     .name = "Delay Note",
     .type = EffectSetting::Type::list,
     .max = detail::last_of(delay_choices.size()),
     .initial = 7.0, // 1/16
     .choices = delay_choices},
}};

} // namespace

void check_settings(const Follower& follower)
{
    detail::check_for_project(follower);
}

std::span<const EffectSetting> Follower::settings() const noexcept EVENFLOW_REALTIME
{
    return follower_settings;
}

double follower_scaled(const Follower& follower, double level) noexcept EVENFLOW_REALTIME
{
    if (!(level > 0.0)) {
        return 0.0;
    }
    if (follower.scale == FollowerScale::linear) {
        return std::min(level, 1.0);
    }
    const double decibels = 20.0 * std::log10(level);
    const double span = follower.ceiling_db - follower.floor_db;
    if (!(span > 0.0)) {
        // A range turned round is a switch at its ceiling.
        return decibels >= follower.ceiling_db ? 1.0 : 0.0;
    }
    return std::clamp((decibels - follower.floor_db) / span, 0.0, 1.0);
}

} // namespace evenflow::engine
