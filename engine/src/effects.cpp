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


constexpr std::array<EffectSettingChoice, DelayNote::count> delay_notes{{
    {.word = "1/16t", .name = "1/16 triplet"},
    {.word = "1/16", .name = "1/16"},
    {.word = "1/8t", .name = "1/8 triplet"},
    {.word = "1/16d", .name = "1/16 dotted"},
    {.word = "1/8", .name = "1/8"},
    {.word = "1/4t", .name = "1/4 triplet"},
    {.word = "1/8d", .name = "1/8 dotted"},
    {.word = "1/4", .name = "1/4"},
    {.word = "5/16", .name = "5/16"},
    {.word = "1/2t", .name = "1/2 triplet"},
    {.word = "1/4d", .name = "1/4 dotted"},
    {.word = "7/16", .name = "7/16"},
    {.word = "1/2", .name = "1/2"},
    {.word = "9/16", .name = "9/16"},
    {.word = "5/8", .name = "5/8"},
    {.word = "11/16", .name = "11/16"},
    {.word = "1/2d", .name = "1/2 dotted"},
    {.word = "13/16", .name = "13/16"},
    {.word = "7/8", .name = "7/8"},
    {.word = "15/16", .name = "15/16"},
    {.word = "1/1", .name = "1/1"},
}};

constexpr std::array<EffectSettingChoice, DelayChange::count> delay_changes{{
    {.word = "glide", .name = "Glide"},
    {.word = "fade", .name = "Fade"},
}};

constexpr std::array<EffectSetting, DelaySetting::count> delay_settings{{
    {.key = "synced", .name = "Sync", .type = EffectSetting::Type::flag, .initial = 1.0},
    {.key = "linked", .name = "Link", .type = EffectSetting::Type::flag, .initial = 1.0},
    {.key = "left_note",
     .name = "Left Note",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(DelayNote::count - 1),
     .initial = static_cast<double>(DelayNote::eighth_dotted),
     .choices = delay_notes},
    {.key = "right_note",
     .name = "Right Note",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(DelayNote::count - 1),
     .initial = static_cast<double>(DelayNote::eighth_dotted),
     .choices = delay_notes},
    {.key = "left_time",
     .name = "Left Time",
     .min = 1.0,
     .max = 5000.0,
     .initial = 250.0,
     .unit = "ms",
     .logarithmic = true},
    {.key = "right_time",
     .name = "Right Time",
     .min = 1.0,
     .max = 5000.0,
     .initial = 250.0,
     .unit = "ms",
     .logarithmic = true},
    {.key = "offset", .name = "Offset", .min = -33.0, .max = 33.0, .unit = "%"},
    {.key = "change",
     .name = "Change",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(DelayChange::count - 1),
     .initial = static_cast<double>(DelayChange::glide),
     .choices = delay_changes},
    {.key = "ping_pong", .name = "Ping-pong", .type = EffectSetting::Type::flag},
    {.key = "feedback",
     .name = "Feedback",
     .min = 0.0,
     .max = 110.0,
     .initial = 40.0,
     .unit = "%"},
    {.key = "low_cut", .name = "Low Cut", .type = EffectSetting::Type::flag},
    {.key = "low_cut_frequency",
     .name = "Low Cut Freq",
     .min = 20.0,
     .max = 5000.0,
     .initial = 100.0,
     .unit = "Hz",
     .logarithmic = true},
    {.key = "high_cut", .name = "High Cut", .type = EffectSetting::Type::flag},
    {.key = "high_cut_frequency",
     .name = "High Cut Freq",
     .min = 200.0,
     .max = 20000.0,
     .initial = 8000.0,
     .unit = "Hz",
     .logarithmic = true},
    {.key = "freeze", .name = "Freeze", .type = EffectSetting::Type::flag},
    {.key = "mix", .name = "Mix", .min = 0.0, .max = 100.0, .initial = 100.0, .unit = "%"},
}};

// In the order of EffectKind.
constexpr std::array<EffectType, 2> types{{
    {.kind = EffectKind::utility,
     .key = "utility",
     .name = "Utility",
     .settings = utility_settings},
    {.kind = EffectKind::delay,
     .key = "delay",
     .name = "Delay",
     .settings = delay_settings,
     .rings_out = true,
     .mix_off_return = 30.0},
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
                                 : DestinationRange::Curve::linear};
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

std::vector<double> EffectType::initial(bool on_return) const
{
    std::vector<double> values;
    values.reserve(settings.size());
    for (const EffectSetting& setting : settings) {
        values.push_back(setting.initial);
    }
    if (!on_return && mix_off_return) {
        if (const auto mix = setting("mix")) {
            values[*mix] = *mix_off_return;
        }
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
