// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/modulator.hpp>

#include "setting_limits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, lfo_waveform_words.size()> waveform_choices{{
    {.word = "sine", .name = "Sine"},
    {.word = "triangle", .name = "Triangle"},
    {.word = "ramp_up", .name = "Ramp Up"},
    {.word = "ramp_down", .name = "Ramp Down"},
    {.word = "square", .name = "Square"},
    {.word = "random", .name = "Random"},
}};

// The words of the cycles are their names too.
constexpr auto cycle_choices = [] {
    std::array<EffectSettingChoice, lfo_cycle_words.size()> choices{};
    for (std::size_t n = 0; n < choices.size(); ++n) {
        choices[n] = {.word = lfo_cycle_words[n].word, .name = lfo_cycle_words[n].word};
    }
    return choices;
}();

// Off, then from Lfo::min_steps to Lfo::max_steps.
constexpr std::array<EffectSettingChoice, Lfo::max_steps - Lfo::min_steps + 2> steps_choices{{
    {"off", "Off"}, {"2", "2"},   {"3", "3"},   {"4", "4"},   {"5", "5"},   {"6", "6"},
    {"7", "7"},     {"8", "8"},   {"9", "9"},   {"10", "10"}, {"11", "11"}, {"12", "12"},
    {"13", "13"},   {"14", "14"}, {"15", "15"}, {"16", "16"}, {"17", "17"}, {"18", "18"},
    {"19", "19"},   {"20", "20"}, {"21", "21"}, {"22", "22"}, {"23", "23"}, {"24", "24"},
}};

constexpr double last_of(std::size_t count) noexcept
{
    return static_cast<double>(count - 1);
}

constexpr std::array<EffectSetting, LfoSetting::count> lfo_settings{{
    {.key = "level", .name = "Level", .max = 1.0, .initial = 1.0, .decimals = 2},
    {.key = "bias", .name = "Bias", .min = -1.0, .max = 1.0, .decimals = 2},
    {.key = "waveform",
     .name = "Waveform",
     .type = EffectSetting::Type::list,
     .max = last_of(waveform_choices.size()),
     .choices = waveform_choices},
    {.key = "rate_hz",
     .name = "Rate",
     .min = Lfo::min_rate_hz,
     .max = Lfo::times_ten_factor * Lfo::max_rate_hz,
     .initial = Lfo::default_rate_hz,
     .unit = "Hz",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "synced", .name = "Sync", .type = EffectSetting::Type::flag},
    {.key = "cycle",
     .name = "Cycle",
     .type = EffectSetting::Type::list,
     .max = last_of(cycle_choices.size()),
     .initial = 18.0, // 1 bar
     .choices = cycle_choices},
    {.key = "phase_degrees", .name = "Phase", .max = 360.0, .unit = "\xc2\xb0"},
    {.key = "shape", .name = "Shape", .min = -Lfo::max_shape, .max = Lfo::max_shape, .decimals = 2},
    {.key = "steps",
     .name = "Steps",
     .type = EffectSetting::Type::list,
     .max = last_of(steps_choices.size()),
     .choices = steps_choices},
    {.key = "jitter", .name = "Jitter", .max = 1.0, .decimals = 2},
    {.key = "smooth", .name = "Smooth", .max = 1.0, .decimals = 2},
    {.key = "hold", .name = "Hold", .type = EffectSetting::Type::flag},
}};

std::size_t nearest(double value, std::size_t count) noexcept EVENFLOW_REALTIME
{
    // A NaN is the first.
    const double place = std::round(value);
    return place > 0.0 ? std::min(static_cast<std::size_t>(place), count - 1) : 0;
}

double within(double value, double least, double most) noexcept EVENFLOW_REALTIME
{
    return value > least ? std::min(value, most) : least; // a NaN is the least
}

} // namespace

const char* modulator_kind_word(const ModulatorKind&) noexcept
{
    return "lfo";
}

const char* modulator_kind_name(const ModulatorKind&) noexcept
{
    return "LFO";
}

std::string modulator_stem(const ModulatorKind& kind, bool projects)
{
    return (projects ? "Project " : "") + std::string(modulator_kind_name(kind)) + " ";
}

void check_settings(const Modulator& modulator)
{
    const detail::SettingLimits limits([](std::string_view, const std::string& message) {
        throw std::invalid_argument("Project: " + message);
    });
    Modulator::describe(modulator, limits);
    if (modulator.name.empty()) {
        throw std::invalid_argument("Project: a Modulator has a name");
    }
    std::visit([](const auto& kind) { check_settings(kind); }, modulator.kind);
}

std::span<const EffectSetting> modulator_settings(const ModulatorKind&) noexcept
{
    return lfo_settings;
}

double modulator_setting(const Modulator& modulator, std::size_t setting) noexcept
{
    if (setting == ModulatorSetting::level) {
        return modulator.level;
    }
    if (setting == ModulatorSetting::bias) {
        return modulator.bias;
    }
    const Lfo& lfo = std::get<Lfo>(modulator.kind);
    const auto place_of = [](const auto& words, const auto& value) {
        std::size_t place = 0;
        while (place + 1 < words.size() && !(words[place].value == value)) {
            ++place;
        }
        return static_cast<double>(place);
    };
    switch (setting) {
    case LfoSetting::waveform: return place_of(lfo_waveform_words, lfo.waveform);
    case LfoSetting::rate: return lfo.rate_hz;
    case LfoSetting::synced: return lfo.synced ? 1.0 : 0.0;
    case LfoSetting::cycle: return place_of(lfo_cycle_words, lfo.cycle);
    case LfoSetting::phase: return lfo.phase_degrees;
    case LfoSetting::shape: return lfo.shape;
    case LfoSetting::steps:
        return lfo.steps < Lfo::min_steps ? 0.0 : static_cast<double>(lfo.steps - 1);
    case LfoSetting::jitter: return lfo.jitter;
    case LfoSetting::smooth: return lfo.smooth;
    case LfoSetting::hold: return lfo.hold ? 1.0 : 0.0;
    default: return 0.0;
    }
}

void set_lfo_setting(Lfo& lfo, std::size_t setting, double value) noexcept EVENFLOW_REALTIME
{
    switch (setting) {
    case LfoSetting::waveform:
        lfo.waveform = lfo_waveform_words[nearest(value, lfo_waveform_words.size())].value;
        break;
    case LfoSetting::rate:
        lfo.rate_hz = within(value, Lfo::min_rate_hz, Lfo::times_ten_factor * Lfo::max_rate_hz);
        break;
    case LfoSetting::synced: lfo.synced = nearest(value, 2) == 1; break;
    case LfoSetting::cycle:
        lfo.cycle = lfo_cycle_words[nearest(value, lfo_cycle_words.size())].value;
        break;
    case LfoSetting::phase: lfo.phase_degrees = within(value, 0.0, 360.0); break;
    case LfoSetting::shape: lfo.shape = within(value, -Lfo::max_shape, Lfo::max_shape); break;
    case LfoSetting::steps: {
        const std::size_t place = nearest(value, steps_choices.size());
        lfo.steps = place == 0 ? 0 : static_cast<int>(place) + 1;
        break;
    }
    case LfoSetting::jitter: lfo.jitter = within(value, 0.0, 1.0); break;
    case LfoSetting::smooth: lfo.smooth = within(value, 0.0, 1.0); break;
    case LfoSetting::hold: lfo.hold = nearest(value, 2) == 1; break;
    default: break;
    }
}

} // namespace evenflow::engine
