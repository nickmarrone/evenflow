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

constexpr std::array<EffectSettingChoice, EqSlope::count> eq_slopes{{
    {.word = "24", .name = "24 dB/oct"},
    {.word = "48", .name = "48 dB/oct"},
}};

constexpr std::array<EffectSetting, EqSetting::count> eq_settings{{
    {.key = "low",
     .name = "Low",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 6.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "mid",
     .name = "Mid",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 6.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "high",
     .name = "High",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 6.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "low_kill", .name = "Kill Low", .type = EffectSetting::Type::flag},
    {.key = "mid_kill", .name = "Kill Mid", .type = EffectSetting::Type::flag},
    {.key = "high_kill", .name = "Kill High", .type = EffectSetting::Type::flag},
    {.key = "low_split",
     .name = "Low Split",
     .type = EffectSetting::Type::number,
     .min = 50.0,
     .max = 1000.0,
     .initial = 250.0,
     .unit = "Hz",
     .decimals = 0,
     .logarithmic = true},
    {.key = "high_split",
     .name = "High Split",
     .type = EffectSetting::Type::number,
     .min = 1000.0,
     .max = 12000.0,
     .initial = 2500.0,
     .unit = "Hz",
     .decimals = 2,
     .logarithmic = true},
    {.key = "slope",
     .name = "Slope",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(EqSlope::count - 1),
     .choices = eq_slopes},
}};

constexpr std::array<EffectSettingChoice, ParametricEqTypes::count> parametric_eq_types{{
    {.word = "bell", .name = "Bell"},
    {.word = "low_shelf", .name = "Low Shelf"},
    {.word = "high_shelf", .name = "High Shelf"},
    {.word = "low_cut_12", .name = "Low Cut 12"},
    {.word = "low_cut_24", .name = "Low Cut 24"},
    {.word = "low_cut_48", .name = "Low Cut 48"},
    {.word = "high_cut_12", .name = "High Cut 12"},
    {.word = "high_cut_24", .name = "High Cut 24"},
    {.word = "high_cut_48", .name = "High Cut 48"},
    {.word = "notch", .name = "Notch"},
}};

constexpr std::array<EffectSettingChoice, ParametricEqSides::count> parametric_eq_sides{{
    {.word = "both", .name = "Both"},
    {.word = "left", .name = "Left"},
    {.word = "right", .name = "Right"},
    {.word = "mid", .name = "Mid"},
    {.word = "side", .name = "Side"},
}};

#define EVENFLOW_PARAMETRIC_EQ_BAND(N, TYPE, FREQ)                                          \
    {.key = "band" #N "_on",                                                               \
         .name = #N " On",                                                                  \
         .type = EffectSetting::Type::flag,                                                 \
         .starts_group = true},                                                               \
        {.key = "band" #N "_type",                                                          \
         .name = #N " Type",                                                                \
         .type = EffectSetting::Type::list,                                                 \
         .max = static_cast<double>(ParametricEqTypes::count - 1),                          \
         .initial = TYPE,                                                                   \
         .choices = parametric_eq_types},                                                   \
        {.key = "band" #N "_frequency",                                                     \
         .name = #N " Freq",                                                                \
         .type = EffectSetting::Type::number,                                               \
         .min = 20.0,                                                                       \
         .max = 20000.0,                                                                    \
         .initial = FREQ,                                                                   \
         .unit = "Hz",                                                                      \
         .logarithmic = true},                                                              \
        {.key = "band" #N "_gain",                                                          \
         .name = #N " Gain",                                                                \
         .type = EffectSetting::Type::number,                                               \
         .min = -18.0,                                                                      \
         .max = 18.0,                                                                       \
         .initial = 0.0,                                                                    \
         .unit = "dB",                                                                      \
         .decimals = 1},                                                                    \
        {.key = "band" #N "_q",                                                             \
         .name = #N " Q",                                                                   \
         .type = EffectSetting::Type::number,                                               \
         .min = 0.1,                                                                        \
         .max = 18.0,                                                                       \
         .initial = 0.71,                                                                   \
         .decimals = 2,                                                                     \
         .logarithmic = true},                                                              \
        {.key = "band" #N "_sides",                                                         \
         .name = #N " Sides",                                                               \
         .type = EffectSetting::Type::list,                                                 \
         .max = static_cast<double>(ParametricEqSides::count - 1),                          \
         .choices = parametric_eq_sides},

constexpr std::array<EffectSetting, ParametricEqSetting::count> parametric_eq_settings{{
    EVENFLOW_PARAMETRIC_EQ_BAND(1, 4, 30.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(2, 1, 100.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(3, 0, 250.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(4, 0, 800.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(5, 0, 2500.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(6, 0, 6000.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(7, 2, 10000.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(8, 7, 18000.0)
    {.key = "output",
     .name = "Output",
     .type = EffectSetting::Type::number,
     .min = -18.0,
     .max = 18.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1,
     .starts_group = true},
}};

#undef EVENFLOW_PARAMETRIC_EQ_BAND

// In the order of EffectKind.
constexpr std::array<EffectType, 3> types{{
    {.kind = EffectKind::utility,
     .key = "utility",
     .name = "Utility",
     .settings = utility_settings},
    {.kind = EffectKind::eq,
     .key = "eq",
     .name = "EQ",
     .settings = eq_settings},
    {.kind = EffectKind::parametric_eq,
     .key = "parametric_eq",
     .name = "Parametric EQ",
     .settings = parametric_eq_settings},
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
        return {.min = min,
                .max = max,
                .curve = logarithmic ? DestinationRange::Curve::logarithmic
                                     : DestinationRange::Curve::linear};
    }
    return {.min = min, .max = max};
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
