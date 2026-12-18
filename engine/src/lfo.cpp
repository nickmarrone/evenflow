// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/lfo.hpp>

#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>

namespace evenflow::engine {

void check_settings(const Lfo& lfo)
{
    const detail::SettingLimits limits([](std::string_view, const std::string& message) {
        throw std::invalid_argument("Project: " + message);
    });
    Lfo::describe(lfo, limits);
}

double bent(double output, double curve) noexcept EVENFLOW_REALTIME
{
    const double half = 0.5 + 0.4 * curve;
    const double size = std::abs(output);
    return output / ((1.0 / half - 2.0) * (1.0 - size) + 1.0);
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

// A value from -1 to +1 that goes by its place in its series only, though it looks
// like chance: splitmix64, a mixer whose every input bit changes about half of the
// output's.
double random(std::uint64_t series, std::uint64_t place) noexcept EVENFLOW_REALTIME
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

// `output` at the level of the part of the range it is in, of `steps` equal ones.
double stepped(double output, int steps) noexcept EVENFLOW_REALTIME
{
    const double part = std::floor(0.5 * (output + 1.0) * steps);
    return 2.0 * std::clamp(part, 0.0, steps - 1.0) / (steps - 1.0) - 1.0;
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
        output = std::sin(0.5 * std::numbers::pi * triangle(phase, first));
        break;
    case LfoWaveform::triangle: output = triangle(phase, first); break;
    case LfoWaveform::ramp_up: output = 2.0 * bent(phase, -lfo.shape) - 1.0; break;
    case LfoWaveform::ramp_down: output = 1.0 - 2.0 * bent(phase, -lfo.shape); break;
    case LfoWaveform::square: return phase < first ? 1.0 : -1.0;
    case LfoWaveform::random: return random(seed, cycle);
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
    const double from = random(series, first);
    return from + (place - before) * (random(series, first + 1) - from);
}

} // namespace

double lfo_output(const Lfo& lfo, double phase, std::uint64_t cycle, std::uint64_t seed) noexcept
    EVENFLOW_REALTIME
{
    const double output = waveform_output(lfo, phase, cycle, seed);
    return lfo.jitter == 0.0 ? output
                             : output + lfo.jitter * (wander(phase, cycle, seed) - output);
}

} // namespace evenflow::engine
