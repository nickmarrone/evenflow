// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The LFO: its settings, as the document holds them, and the output they make.

#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstdint>
#include <string_view>

namespace evenflow::engine {

// A Modulator's stable identity, unique across the Project like every other id,
// so a Source can name it wherever it lives, on a Track or on the Project.
enum class ModulatorId : std::uint64_t {};

// The LFO's waveforms (LFO-2). Over a cycle:
enum class LfoWaveform : std::uint8_t {
    sine,      // from 0 up to +1, down to -1 and back
    triangle,  // the same, in straight lines
    ramp_up,   // from -1 to +1
    ramp_down, // from +1 to -1
    square,    // +1, then -1
    random,    // one value from -1 to +1, another each cycle
};
inline constexpr std::array<SettingWord<LfoWaveform>, 6> lfo_waveform_words{
    {{LfoWaveform::sine, "sine"},
     {LfoWaveform::triangle, "triangle"},
     {LfoWaveform::ramp_up, "ramp_up"},
     {LfoWaveform::ramp_down, "ramp_down"},
     {LfoWaveform::square, "square"},
     {LfoWaveform::random, "random"}}};

// Whether Shape and Steps do anything to a waveform (LFO-4).
[[nodiscard]] constexpr bool takes_shape(LfoWaveform waveform) noexcept
{
    return waveform != LfoWaveform::random;
}
[[nodiscard]] constexpr bool takes_steps(LfoWaveform waveform) noexcept
{
    return waveform != LfoWaveform::square && waveform != LfoWaveform::random;
}

// An LFO (LFO-1): a bipolar Modulator, its output from -1 to +1, running
// freely at its rate from phase 0. It lists its settings in `describe`
// (settings.hpp).
struct Lfo {
    // LFO-3: free from 0.01 Hz, up to 400 Hz with the x10 range.
    static constexpr double min_rate_hz = 0.01;
    static constexpr double max_rate_hz = 400.0;
    // Until synced rates exist (LFO-3), a new LFO runs at 1 Hz (proposed).
    static constexpr double default_rate_hz = 1.0;
    static constexpr double max_shape = 1.0;
    static constexpr int min_steps = 2;
    static constexpr int max_steps = 24;

    ModulatorId id{};
    LfoWaveform waveform = LfoWaveform::sine;
    double rate_hz = default_rate_hz;
    // LFO-4, from -1 to +1. Above 0, what the cycle starts with takes longer: the
    // way up of a sine or a triangle, the high part of a square, the first half of a
    // ramp's way. A waveform that takes neither this nor Steps only keeps them.
    double shape = 0.0;
    // LFO-4: how many levels the output has, evenly spaced from -1 to +1; fewer than
    // min_steps is off.
    int steps = 0;
    // LFO-5, both from 0 to 1. Jitter is how much of the output is a random wander
    // instead of the waveform. Smooth limits how fast the output moves: all the way
    // from -1 to +1 takes it that part of half a cycle.
    double jitter = 0.0;
    double smooth = 0.0;
    // LFO-6: what the output is multiplied by, from 0 to 1, and then shifted by, from
    // -1 to +1; it goes no further than -1 and +1.
    double level = 1.0;
    double bias = 0.0;
    // LFO-9: the output stays where it is.
    bool hold = false;

    template <typename Self, typename Settings>
    static void describe(Self& lfo, Settings& settings)
    {
        settings.word("waveform", lfo.waveform, lfo_waveform_words);
        settings.number("rate_hz", lfo.rate_hz, min_rate_hz, max_rate_hz);
        settings.number("shape", lfo.shape, -max_shape, max_shape);
        settings.whole("steps", lfo.steps, 0, max_steps);
        settings.number("jitter", lfo.jitter, 0.0, 1.0);
        settings.number("smooth", lfo.smooth, 0.0, 1.0);
        settings.number("level", lfo.level, 0.0, 1.0);
        settings.number("bias", lfo.bias, -1.0, 1.0);
        settings.flag("hold", lfo.hold, false);
    }

    // Whether the two have the same output at the same phase, but for Level and Bias.
    [[nodiscard]] bool same_waveform(const Lfo& other) const noexcept EVENFLOW_REALTIME
    {
        return waveform == other.waveform && shape == other.shape && steps == other.steps
               && jitter == other.jitter && smooth == other.smooth;
    }

    friend bool operator==(const Lfo&, const Lfo&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const Lfo& lfo);

// The output at `phase`, from 0 to below 1, of the cycle counted as `cycle`, before
// Smooth, Level and Bias (LfoPlayer). It goes by nothing else, so an LFO can be worked out for any time; a random one has
// the same values in the same cycles.
[[nodiscard]] double lfo_output(const Lfo& lfo, double phase, std::uint64_t cycle) noexcept
    EVENFLOW_REALTIME;

// `output` bent by `curve`, both from -1 to +1 (MOD-4): -1, 0 and +1 stay, and half
// of it becomes 0.5 + 0.4 * curve. Its slope is finite everywhere, so a smooth
// output stays smooth, and the opposite curve undoes it.
[[nodiscard]] double bent(double output, double curve) noexcept EVENFLOW_REALTIME;

} // namespace evenflow::engine
