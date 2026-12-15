// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/effects.hpp>

#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/lfo.hpp>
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

constexpr std::array<EffectSettingChoice, FilterType::count> filter_types{{
    {.word = "low_pass", .name = "Low Pass"},
    {.word = "high_pass", .name = "High Pass"},
    {.word = "band_pass", .name = "Band Pass"},
    {.word = "notch", .name = "Notch"},
}};

constexpr std::array<EffectSettingChoice, FilterSlope::count> filter_slopes{{
    {.word = "12", .name = "12 dB/oct"},
    {.word = "24", .name = "24 dB/oct"},
}};

constexpr std::array<EffectSettingChoice, lfo_waveform_words.size()> filter_waveforms{{
    {.word = lfo_waveform_words[0].word, .name = "Sine"},
    {.word = lfo_waveform_words[1].word, .name = "Triangle"},
    {.word = lfo_waveform_words[2].word, .name = "Ramp Up"},
    {.word = lfo_waveform_words[3].word, .name = "Ramp Down"},
    {.word = lfo_waveform_words[4].word, .name = "Square"},
    {.word = lfo_waveform_words[5].word, .name = "Random"},
}};

constexpr auto filter_cycle_choices()
{
    std::array<EffectSettingChoice, lfo_cycle_words.size()> choices{};
    for (std::size_t n = 0; n < choices.size(); ++n) {
        choices[n] = {.word = lfo_cycle_words[n].word, .name = lfo_cycle_words[n].word};
    }
    return choices;
}
constexpr std::array<EffectSettingChoice, lfo_cycle_words.size()> filter_cycles =
    filter_cycle_choices();

// 1 bar is the default cycle (LFO-3).
constexpr double default_cycle = 18.0;

constexpr std::array<EffectSetting, FilterSetting::count> filter_settings{{
    {.key = "type",
     .name = "Type",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(FilterType::count - 1),
     .choices = filter_types},
    {.key = "slope",
     .name = "Slope",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(FilterSlope::count - 1),
     .initial = static_cast<double>(FilterSlope::twenty_four),
     .choices = filter_slopes},
    {.key = "frequency",
     .name = "Frequency",
     .min = 20.0,
     .max = 20000.0,
     .initial = 20000.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "resonance",
     .name = "Resonance",
     .max = 100.0,
     .unit = "%"},
    {.key = "drive",
     .name = "Drive",
     .max = 24.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "envelope",
     .name = "Envelope",
     .min = -8.0,
     .max = 8.0,
     .unit = "oct",
     .decimals = 2},
    {.key = "attack",
     .name = "Attack",
     .max = 5000.0,
     .initial = 5.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::cubic},
    {.key = "release",
     .name = "Release",
     .max = 5000.0,
     .initial = 150.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::cubic},
    {.key = "lfo",
     .name = "LFO",
     .max = 8.0,
     .unit = "oct",
     .decimals = 2},
    {.key = "lfo_waveform",
     .name = "LFO Wave",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(lfo_waveform_words.size() - 1),
     .choices = filter_waveforms},
    {.key = "lfo_synced",
     .name = "LFO Sync",
     .type = EffectSetting::Type::flag,
     .initial = 1.0},
    {.key = "lfo_cycle",
     .name = "LFO Cycle",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(lfo_cycle_words.size() - 1),
     .initial = default_cycle,
     .choices = filter_cycles},
    {.key = "lfo_rate",
     .name = "LFO Rate",
     .min = 0.01,
     .max = 400.0,
     .initial = 1.0,
     .unit = "Hz",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "lfo_phase",
     .name = "Stereo Phase",
     .max = 360.0,
     .unit = "\u00b0"},
    {.key = "mix",
     .name = "Mix",
     .max = 100.0,
     .initial = 100.0,
     .unit = "%"},
}};

// In the order of EffectKind.
constexpr std::array<EffectType, 2> types{{
    {.kind = EffectKind::utility,
     .key = "utility",
     .name = "Utility",
     .settings = utility_settings},
    {.kind = EffectKind::filter,
     .key = "filter",
     .name = "Filter",
     .settings = filter_settings},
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
        switch (curve) {
        case Curve::linear: return {.min = min, .max = max};
        case Curve::logarithmic:
            return {.min = min, .max = max, .curve = DestinationRange::Curve::logarithmic};
        case Curve::cubic:
            return {.min = min, .max = max, .curve = DestinationRange::Curve::cubic};
        }
        break;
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
