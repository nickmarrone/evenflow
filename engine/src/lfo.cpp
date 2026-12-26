// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/lfo.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cmath>
#include <numbers>
#include <span>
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

// Off, then from Lfo::min_steps to Lfo::max_steps.
constexpr std::array<EffectSettingChoice, Lfo::max_steps - Lfo::min_steps + 2> steps_choices{{
    {"off", "Off"}, {"2", "2"},   {"3", "3"},   {"4", "4"},   {"5", "5"},   {"6", "6"},
    {"7", "7"},     {"8", "8"},   {"9", "9"},   {"10", "10"}, {"11", "11"}, {"12", "12"},
    {"13", "13"},   {"14", "14"}, {"15", "15"}, {"16", "16"}, {"17", "17"}, {"18", "18"},
    {"19", "19"},   {"20", "20"}, {"21", "21"}, {"22", "22"}, {"23", "23"}, {"24", "24"},
}};

constexpr std::array<EffectSetting, LfoSetting::count> lfo_settings{{
    detail::level_setting,
    detail::bias_setting,
    {.key = "waveform",
     .name = "Waveform",
     .type = EffectSetting::Type::list,
     .max = detail::last_of(waveform_choices.size()),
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
    detail::cycle_setting("cycle", "Cycle", 18.0), // 1 bar
    {.key = "phase_degrees", .name = "Phase", .max = 360.0, .unit = "\xc2\xb0"},
    {.key = "shape",
     .name = "Shape",
     .min = -Lfo::max_shape,
     .max = Lfo::max_shape,
     .decimals = 2,
     .share = true},
    {.key = "steps",
     .name = "Steps",
     .type = EffectSetting::Type::list,
     .max = detail::last_of(steps_choices.size()),
     .choices = steps_choices},
    {.key = "jitter", .name = "Jitter", .max = 1.0, .decimals = 2, .share = true},
    {.key = "smooth", .name = "Smooth", .max = 1.0, .decimals = 2, .share = true},
    {.key = "hold", .name = "Hold", .type = EffectSetting::Type::flag},
    detail::starting_gate,
}};

} // namespace

void check_settings(const Lfo& lfo)
{
    detail::check_for_project(lfo);
}

std::span<const EffectSetting> Lfo::settings() const noexcept EVENFLOW_REALTIME
{
    return lfo_settings;
}

double bent(double output, double curve) noexcept EVENFLOW_REALTIME
{
    return Bend(curve).of(output);
}

namespace {

// A triangle that takes `up` of its cycle on the way up, half of that at either
// end of the cycle: from 0 up to +1, down to -1 and back to 0.
double triangle(double phase, double up) noexcept EVENFLOW_REALTIME
{
    const double top = 0.5 * up;
    if (phase < top) {
        return phase / top;
    }
    if (phase <= 1.0 - top && up < 1.0) {
        return 1.0 - 2.0 * (phase - top) / (1.0 - up);
    }
    return (phase - 1.0) / top;
}


// `output` at the level of the part of the range it is in, of `steps` equal ones.
double stepped(double output, int steps) noexcept EVENFLOW_REALTIME
{
    const double part = std::floor(0.5 * (output + 1.0) * steps);
    return 2.0 * std::clamp(part, 0.0, steps - 1.0) / (steps - 1.0) - 1.0;
}

// The sine of `quarters` quarters of a turn, from -1 to +1: its series, which is as exact
// as std::sin() there with these terms, and which a compiler can work out several at a time.
double sine_of(double quarters) noexcept EVENFLOW_REALTIME
{
    constexpr int terms = 11;
    constexpr auto series = [] {
        std::array<double, terms> of{};
        long double term = std::numbers::pi_v<long double> / 2;
        const long double square = term * term;
        for (int n = 0; n < terms; ++n) {
            of[static_cast<std::size_t>(n)] = static_cast<double>(term);
            term *= -square / static_cast<long double>((2 * n + 2) * (2 * n + 3));
        }
        of[0] = static_cast<double>(std::numbers::pi_v<long double> / 2 - 1);
        return of;
    }();
    const double square = quarters * quarters;
    double sum = series[terms - 1];
    for (std::size_t n = terms - 1; n-- > 0;) {
        sum = sum * square + series[n];
    }
    // The whole of the first term is added last, which makes the ends exactly 1.
    return quarters + quarters * sum;
}

// The waveform, with its Shape and Steps.
double waveform_output(const Lfo& lfo, double phase, std::uint64_t cycle,
                       std::uint64_t seed) noexcept
    EVENFLOW_REALTIME
{
    // How much of the cycle its first part takes.
    const double first = 0.5 + 0.5 * lfo.shape;
    double output = 0.0;
    switch (lfo.waveform) {
    case LfoWaveform::sine:
        output = sine_of(triangle(phase, first));
        break;
    case LfoWaveform::triangle: output = triangle(phase, first); break;
    case LfoWaveform::ramp_up: output = 2.0 * bent(phase, -lfo.shape) - 1.0; break;
    case LfoWaveform::ramp_down: output = 1.0 - 2.0 * bent(phase, -lfo.shape); break;
    case LfoWaveform::square: return phase < first ? 1.0 : -1.0;
    case LfoWaveform::random: return random_value(seed, cycle);
    }
    return lfo.steps < Lfo::min_steps ? output : stepped(output, lfo.steps);
}

// In a straight line from one random value to the next, 8 times a cycle.
double wander(double phase, std::uint64_t cycle, std::uint64_t seed) noexcept EVENFLOW_REALTIME
{
    constexpr std::uint64_t values = 8;
    // Not the series that a random waveform's values are from.
    const std::uint64_t series = ~seed;
    const double place = phase * static_cast<double>(values);
    const double before = std::floor(place);
    const std::uint64_t first = cycle * values + static_cast<std::uint64_t>(before);
    const double from = random_value(series, first);
    return from + (place - before) * (random_value(series, first + 1) - from);
}

} // namespace

// splitmix64, a mixer whose every input bit changes about half of the output's.
double random_value(std::uint64_t series, std::uint64_t place) noexcept EVENFLOW_REALTIME
{
    const auto mix = [](std::uint64_t bits) noexcept EVENFLOW_REALTIME {
        bits += 0x9e3779b97f4a7c15U;
        bits = (bits ^ (bits >> 30U)) * 0xbf58476d1ce4e5b9U;
        bits = (bits ^ (bits >> 27U)) * 0x94d049bb133111ebU;
        return bits ^ (bits >> 31U);
    };
    const std::uint64_t bits = mix(mix(series) ^ place);
    // The upper 53 bits: as many as a double holds.
    return static_cast<double>(bits >> 11U) * 0x1.0p-52 - 1.0;
}

void lfo_outputs(const Lfo& lfo, std::span<double> phases) noexcept EVENFLOW_REALTIME
{
    if (lfo.waveform == LfoWaveform::sine && lfo.steps < Lfo::min_steps) {
        const double first = 0.5 + 0.5 * lfo.shape;
        for (double& place : phases) {
            place = triangle(place, first);
        }
        for (double& place : phases) {
            place = sine_of(place);
        }
        return;
    }
    for (double& place : phases) {
        place = waveform_output(lfo, place, 0, 0);
    }
}

double lfo_output(const Lfo& lfo, double phase, std::uint64_t cycle, std::uint64_t seed) noexcept
    EVENFLOW_REALTIME
{
    const double output = waveform_output(lfo, phase, cycle, seed);
    return lfo.jitter == 0.0 ? output
                             : output + lfo.jitter * (wander(phase, cycle, seed) - output);
}

} // namespace evenflow::engine
