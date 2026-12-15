// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/effects.hpp>

#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/mixer.hpp>

#include "json.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace evenflow::engine {
namespace {

constexpr double silence_db = -std::numeric_limits<double>::infinity();

constexpr std::array<EffectSettingChoice, UtilitySides::count> utility_sides{{
    {.word = "stereo", .name = "Stereo"},
    {.word = "left", .name = "Left to both"},
    {.word = "right", .name = "Right to both"},
    {.word = "swapped", .name = "Swapped"},
    {.word = "mono", .name = "Mono"},
}};

constexpr std::array<EffectSettingChoice, DetectChoice::count> detect_choices{{
    {.word = "peak", .name = "Peak"},
    {.word = "rms", .name = "RMS"},
}};

constexpr std::array<EffectSettingChoice, LookAheadChoice::count> look_ahead_choices{{
    {.word = "off", .name = "Off"},
    {.word = "1", .name = "1 ms"},
    {.word = "5", .name = "5 ms"},
    {.word = "10", .name = "10 ms"},
}};

constexpr std::array<EffectSetting, UtilitySetting::count> utility_settings{{
    {.key = "sides",
     .name = "Sides",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(UtilitySides::count - 1),
     .choices = utility_sides},
    {.key = "phase_left", .name = "Phase Left", .type = EffectSetting::Type::flag},
    {.key = "phase_right", .name = "Phase Right", .type = EffectSetting::Type::flag},
    {.key = "width", .name = "Width", .max = 200.0, .initial = 100.0, .unit = "%"},
    {.key = "gain",
     .name = "Gain",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 24.0,
     .unit = "dB",
     .decimals = 1},
}};

constexpr std::array<EffectSetting, CompressorSetting::count> compressor_settings{{
    {.key = "threshold",
     .name = "Threshold",
     .min = -60.0,
     .max = 0.0,
     .initial = -20.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "ratio",
     .name = "Ratio",
     .min = 1.0,
     .max = 20.0,
     .initial = 4.0,
     .unit = ":1",
     .decimals = 1,
     .logarithmic = true},
    {.key = "limit", .name = "Ratio inf:1", .type = EffectSetting::Type::flag},
    {.key = "knee",
     .name = "Knee",
     .min = 0.0,
     .max = 24.0,
     .initial = 6.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "attack",
     .name = "Attack",
     .min = 0.05,
     .max = 300.0,
     .initial = 10.0,
     .unit = "ms",
     .decimals = 2,
     .logarithmic = true},
    {.key = "release",
     .name = "Release",
     .min = 5.0,
     .max = 3000.0,
     .initial = 100.0,
     .unit = "ms",
     .logarithmic = true},
    {.key = "release_auto", .name = "Auto Release", .type = EffectSetting::Type::flag},
    {.key = "detect",
     .name = "Detect",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(DetectChoice::count - 1),
     .choices = detect_choices},
    {.key = "makeup",
     .name = "Make-up",
     .min = -12.0,
     .max = 24.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "makeup_auto", .name = "Auto Make-up", .type = EffectSetting::Type::flag},
    {.key = "look_ahead",
     .name = "Look Ahead",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(LookAheadChoice::count - 1),
     .choices = look_ahead_choices,
     .modulated = false},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 100.0, .unit = "%"},
}};

// In the order of EffectKind.
constexpr std::array<EffectType, 2> types{{
    {.kind = EffectKind::utility,
     .key = "utility",
     .name = "Utility",
     .settings = utility_settings},
    {.kind = EffectKind::compressor,
     .key = "compressor",
     .name = "Compressor",
     .settings = compressor_settings},
}};

std::string shown(double value)
{
    return json::Value::number(value).text();
}

std::string must_be(std::string_view key)
{
    return "\"" + std::string(key) + "\" must be ";
}

} // namespace

DestinationRange EffectSetting::range() const noexcept
{
    switch (type) {
    case Type::decibels:
        return {.min = 0.0,
                .max = db_to_gain(max),
                .curve = DestinationRange::Curve::volume,
                .smoothed = true};
    case Type::flag:
        return DestinationRange::stepped(0.0, 1.0, 2);
    case Type::list:
        return DestinationRange::stepped(0.0, max, choices.size());
    case Type::number:
        break;
    }
    return {.min = min,
            .max = max,
            .curve = logarithmic ? DestinationRange::Curve::logarithmic
                                 : DestinationRange::Curve::linear,
            .smoothed = true};
}

double EffectSetting::base_of(double value) const noexcept
{
    return type == Type::decibels ? db_to_gain(value) : value;
}

std::optional<std::string> EffectSetting::range_end_refusal(double value) const
{
    // Each is written so that it refuses a NaN too.
    if (type == Type::decibels) {
        return value <= max ? std::nullopt
                            : std::optional(must_be(key) + "at most " + shown(max) + " dB");
    }
    return value >= min && value <= max
               ? std::nullopt
               : std::optional(must_be(key) + "from " + shown(min) + " to " + shown(max));
}

std::optional<std::string> EffectSetting::refusal(double value) const
{
    if (auto refused = range_end_refusal(value)) {
        return refused;
    }
    if ((type == Type::flag || type == Type::list) && value != std::floor(value)) {
        return must_be(key) + "a whole number";
    }
    return std::nullopt;
}

std::optional<std::size_t> EffectType::setting(std::string_view wanted) const noexcept
{
    const auto found = std::ranges::find(settings, wanted, &EffectSetting::key);
    return found == settings.end()
               ? std::nullopt
               : std::optional(static_cast<std::size_t>(found - settings.begin()));
}

std::vector<double> EffectType::initial() const
{
    std::vector<double> values;
    values.reserve(settings.size());
    for (const EffectSetting& setting : settings) {
        values.push_back(setting.initial);
    }
    return values;
}

std::span<const EffectType> effect_types() noexcept
{
    return types;
}

const EffectType& effect_type(EffectKind kind) noexcept
{
    return types[static_cast<std::size_t>(kind)];
}

} // namespace evenflow::engine
