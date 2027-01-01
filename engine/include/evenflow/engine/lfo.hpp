// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The LFO: its settings, as the document holds them, and the output they make.

#include <evenflow/engine/cv_slopes.hpp>
#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace evenflow::engine {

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

enum class NoteFeel : std::uint8_t {
    straight,
    dotted,  // half as long again
    triplet, // three in the time of two
};

// How long a cycle of a synced LFO is (LFO-3): a number of bars of the Project's
// time signature, or else a 1/`note` note.
struct LfoCycle {
    int bars = 1;
    int note = 0;
    NoteFeel feel = NoteFeel::straight;

    // Exact: the shortest note is a multiple of 6 ticks (ADR 0006).
    [[nodiscard]] constexpr Tick ticks(Tick ticks_per_bar) const noexcept
    {
        if (bars > 0) {
            return bars * ticks_per_bar;
        }
        const Tick straight = 4 * ticks_per_quarter_note / note;
        return feel == NoteFeel::dotted    ? straight * 3 / 2
               : feel == NoteFeel::triplet ? straight * 2 / 3
                                           : straight;
    }

    friend constexpr bool operator==(const LfoCycle&, const LfoCycle&) noexcept = default;
};

// Those an LFO can have, the notes from short to long and then the bars.
inline constexpr std::array<SettingWord<LfoCycle>, 22> lfo_cycle_words{
    {{{.bars = 0, .note = 64, .feel = NoteFeel::triplet}, "1/64 triplet"},
     {{.bars = 0, .note = 64}, "1/64"},
     {{.bars = 0, .note = 64, .feel = NoteFeel::dotted}, "1/64 dotted"},
     {{.bars = 0, .note = 32, .feel = NoteFeel::triplet}, "1/32 triplet"},
     {{.bars = 0, .note = 32}, "1/32"},
     {{.bars = 0, .note = 32, .feel = NoteFeel::dotted}, "1/32 dotted"},
     {{.bars = 0, .note = 16, .feel = NoteFeel::triplet}, "1/16 triplet"},
     {{.bars = 0, .note = 16}, "1/16"},
     {{.bars = 0, .note = 16, .feel = NoteFeel::dotted}, "1/16 dotted"},
     {{.bars = 0, .note = 8, .feel = NoteFeel::triplet}, "1/8 triplet"},
     {{.bars = 0, .note = 8}, "1/8"},
     {{.bars = 0, .note = 8, .feel = NoteFeel::dotted}, "1/8 dotted"},
     {{.bars = 0, .note = 4, .feel = NoteFeel::triplet}, "1/4 triplet"},
     {{.bars = 0, .note = 4}, "1/4"},
     {{.bars = 0, .note = 4, .feel = NoteFeel::dotted}, "1/4 dotted"},
     {{.bars = 0, .note = 2, .feel = NoteFeel::triplet}, "1/2 triplet"},
     {{.bars = 0, .note = 2}, "1/2"},
     {{.bars = 0, .note = 2, .feel = NoteFeel::dotted}, "1/2 dotted"},
     {{.bars = 1}, "1 bar"},
     {{.bars = 2}, "2 bars"},
     {{.bars = 4}, "4 bars"},
     {{.bars = 8}, "8 bars"}}};

struct LfoSetting {
    static constexpr std::size_t waveform = 2;
    static constexpr std::size_t rate = 3;
    static constexpr std::size_t synced = 4;
    static constexpr std::size_t cycle = 5;
    static constexpr std::size_t phase = 6;
    static constexpr std::size_t shape = 7;
    static constexpr std::size_t steps = 8; // its place in "Off", "2", ... "24"
    static constexpr std::size_t jitter = 9;
    static constexpr std::size_t smooth = 10;
    static constexpr std::size_t hold = 11;
    static constexpr std::size_t gate = 12;
    static constexpr std::size_t count = 13;
};

// An LFO (LFO-1): a kind of Modulator (modulator.hpp), bipolar, its output from -1
// to +1 before the Modulator's Level and Bias. It lists its settings in `describe`
// (settings.hpp). As it is here it runs freely, as one does that a document says no
// more about; a new one is synced (Project::add_lfo()).
struct Lfo {
    static constexpr ModuleWords words{"lfo", "LFO", "LFO", 'L'};
    static constexpr bool has_level_and_bias = true;
    static constexpr bool runs_per_voice = true;
    static constexpr bool hears_any_per_voice = true;
    // LFO-3. The x10 range is ten times the other, at both ends.
    static constexpr double min_rate_hz = 0.01;
    static constexpr double max_rate_hz = 40.0;
    static constexpr double times_ten_factor = 10.0;
    static constexpr double default_rate_hz = 1.0;
    static constexpr double max_shape = 1.0;
    static constexpr int min_steps = 2;
    static constexpr int max_steps = 24;

    LfoWaveform waveform = LfoWaveform::sine;
    // LFO-3: what it runs at, either by a rate of its own or in step with the
    // transport, a cycle in `cycle`. Each is kept while the other is used. The rate
    // is the one it runs at, whether or not it is set on the x10 range.
    double rate_hz = default_rate_hz;
    bool times_ten = false;
    bool synced = false;
    LfoCycle cycle{};
    // LFO-7: where its cycle starts; 360 is 0 again.
    double phase_degrees = 0.0;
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
    // LFO-9: the output stays where it is.
    bool hold = false;

    template <typename Self, typename Settings>
    static void describe(Self& lfo, Settings& settings)
    {
        // In the order of its table; what is no Destination comes after those.
        settings.word("waveform", lfo.waveform, lfo_waveform_words);
        settings.number("rate_hz", lfo.rate_hz, min_rate_hz, times_ten_factor * max_rate_hz);
        settings.flag("synced", lfo.synced, false);
        settings.word("cycle", lfo.cycle, lfo_cycle_words);
        settings.number("phase_degrees", lfo.phase_degrees, 0.0, 360.0);
        settings.number("shape", lfo.shape, -max_shape, max_shape);
        settings.whole_or_off("steps", lfo.steps, min_steps, max_steps);
        settings.number("jitter", lfo.jitter, 0.0, 1.0);
        settings.number("smooth", lfo.smooth, 0.0, 1.0);
        settings.flag("hold", lfo.hold, false);
        settings.flag("times_ten", lfo.times_ten, false);
    }

    // Whether its rate is set on the x10 range. One beyond the other always is.
    [[nodiscard]] constexpr bool on_times_ten() const noexcept
    {
        return times_ten || rate_hz > max_rate_hz;
    }

    // Whether the two have the same output at the same place.
    [[nodiscard]] bool same_waveform(const Lfo& other) const noexcept EVENFLOW_REALTIME
    {
        return waveform == other.waveform && shape == other.shape && steps == other.steps
               && jitter == other.jitter && smooth == other.smooth
               && phase_degrees == other.phase_degrees;
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static constexpr std::size_t output_count() noexcept
    {
        return SlopeOutput::count;
    }
    [[nodiscard]] std::string output_name(std::size_t output) const
    {
        return SlopeOutput::name(output);
    }
    [[nodiscard]] static constexpr bool one_way(std::size_t output) noexcept
    {
        return output != SlopeOutput::value;
    }
    [[nodiscard]] static constexpr bool is_gate(std::size_t output) noexcept
    {
        return output != SlopeOutput::value;
    }
    [[nodiscard]] static constexpr std::size_t started_by() noexcept { return LfoSetting::gate; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Lfo&, const Lfo&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const Lfo& lfo);

// The output at `phase`, from 0 to below 1, of the cycle counted as `cycle`, before
// Smooth, Level and Bias (CvLfo), its Phase not counted in. It goes by nothing
// else, so an LFO can be worked out for any time; a random one has the same values in
// the same cycles. `seed` picks the series of random values: its Modulator's id.
[[nodiscard]] double lfo_output(const Lfo& lfo, double phase, std::uint64_t cycle,
                                std::uint64_t seed = 0) noexcept EVENFLOW_REALTIME;

// The outputs at many places, put where these were: for a waveform that is the same in
// every cycle, so neither random nor with jitter.
void lfo_outputs(const Lfo& lfo, std::span<double> phases) noexcept EVENFLOW_REALTIME;

// A value from -1 to +1 that goes by its place in its series only, though it looks
// like chance: a random LFO's, a step sequencer's (SEQ-6).
[[nodiscard]] double random_value(std::uint64_t series, std::uint64_t place) noexcept
    EVENFLOW_REALTIME;

// `output` bent by `curve`, both from -1 to +1 (MOD-4): -1, 0 and +1 stay, and half
// of it becomes 0.5 + 0.4 * curve. Its slope is finite everywhere, so a smooth
// output stays smooth, and the opposite curve undoes it.
[[nodiscard]] double bent(double output, double curve) noexcept EVENFLOW_REALTIME;

// The same for many outputs, with what depends on the curve worked out once.
class Bend {
public:
    explicit Bend(double curve) noexcept EVENFLOW_REALTIME
        : give_(1.0 / (0.5 + 0.4 * curve) - 2.0)
    {
    }
    [[nodiscard]] double of(double output) const noexcept EVENFLOW_REALTIME
    {
        return output / (give_ * (1.0 - std::abs(output)) + 1.0);
    }

private:
    double give_;
};

} // namespace evenflow::engine
