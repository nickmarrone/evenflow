// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <compare>
#include <cstdint>

namespace evenflow::engine {

// Musical time: a position or length in ticks, 80 640 to the quarter note
// (ADR 0006), so triplets, quintuplets and septuplets land exactly.
using Tick = std::int64_t;
inline constexpr Tick ticks_per_quarter_note = 80'640;

// A tick as the transport bar shows it: bar and beat counted from 1, and the
// ticks into the beat counted from 0.
struct BarBeatTick {
    std::int64_t bar = 1;
    std::int32_t beat = 1;
    Tick tick = 0;

    friend constexpr bool operator==(const BarBeatTick&, const BarBeatTick&) noexcept = default;
};

// A time signature (TR-5): `numerator` beats to a bar, each beat a
// 1/`denominator` note. The numerator is 1 to 99 and the denominator 1, 2, 4,
// 8 or 16; the default is 4/4.
struct TimeSignature {
    static constexpr std::int32_t min_numerator = 1;
    static constexpr std::int32_t max_numerator = 99;

    std::int32_t numerator = 4;
    std::int32_t denominator = 4;

    [[nodiscard]] static constexpr bool valid_denominator(std::int32_t denominator) noexcept
    {
        return denominator == 1 || denominator == 2 || denominator == 4 || denominator == 8
               || denominator == 16;
    }
    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return numerator >= min_numerator && numerator <= max_numerator
               && valid_denominator(denominator);
    }

    // One beat, in ticks: a whole note is four quarter notes.
    [[nodiscard]] constexpr Tick ticks_per_beat() const noexcept
    {
        return 4 * ticks_per_quarter_note / denominator;
    }
    [[nodiscard]] constexpr Tick ticks_per_bar() const noexcept
    {
        return numerator * ticks_per_beat();
    }

    friend constexpr bool operator==(const TimeSignature&, const TimeSignature&) noexcept = default;
};

// Splits tick t (>= 0) into bars of the time signature, counted from tick 0
// (TR-12). `tick` is the ticks into the beat.
[[nodiscard]] constexpr BarBeatTick bar_beat_tick(Tick t, const TimeSignature& signature) noexcept
{
    const Tick per_beat = signature.ticks_per_beat();
    const Tick beats = t / per_beat;
    return BarBeatTick{.bar = beats / signature.numerator + 1,
                       .beat = static_cast<std::int32_t>(beats % signature.numerator) + 1,
                       .tick = t % per_beat};
}

// The part of the Timeline that is played round and round (TR-18).
struct LoopRange {
    static constexpr Tick least = ticks_per_quarter_note / 4;
    Tick start = 0;
    Tick end = 16 * ticks_per_quarter_note;

    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return start >= 0 && end >= start && end - start >= least;
    }
    friend constexpr bool operator==(const LoopRange&, const LoopRange&) noexcept = default;
};

// Where the bars are (TR-13): those of `signature`, counted from tick `origin`, where
// it last changed, and from 0 until it has. `bars_before` bars, the last of them maybe
// cut short, came before that.
struct Meter {
    TimeSignature signature{};
    Tick origin = 0;
    std::int64_t bars_before = 0;

    // With a new bar of another time signature at tick `at` (>= origin).
    [[nodiscard]] constexpr Meter changed(const TimeSignature& to, Tick at) const noexcept
    {
        const Tick bar = signature.ticks_per_bar();
        return {.signature = to,
                .origin = at,
                .bars_before = bars_before + (at - origin + bar - 1) / bar};
    }

    friend constexpr bool operator==(const Meter&, const Meter&) noexcept = default;
};

[[nodiscard]] constexpr BarBeatTick bar_beat_tick(Tick t, const Meter& meter) noexcept
{
    BarBeatTick at =
        bar_beat_tick(t > meter.origin ? t - meter.origin : 0, meter.signature);
    at.bar += meter.bars_before;
    return at;
}

// A tempo, between 20 and 999 BPM in steps of 0.01 BPM, default 120 (TR-4).
// Kept as a whole number of hundredths of a BPM, so every tempo the user can
// set is exact and converts to samples without rounding (see TickRate).
class Tempo {
public:
    static constexpr std::int32_t min_hundredths_of_bpm = 2'000;
    static constexpr std::int32_t max_hundredths_of_bpm = 99'900;
    static constexpr std::int32_t default_hundredths_of_bpm = 12'000;

    constexpr Tempo() noexcept = default;

    // Clamped into the range.
    [[nodiscard]] static constexpr Tempo from_hundredths_of_bpm(std::int32_t hundredths) noexcept
    {
        Tempo tempo;
        tempo.hundredths_ = hundredths < min_hundredths_of_bpm   ? min_hundredths_of_bpm
                            : hundredths > max_hundredths_of_bpm ? max_hundredths_of_bpm
                                                                 : hundredths;
        return tempo;
    }

    // Rounded to the nearest 0.01 BPM and clamped into the range (NaN gives
    // the minimum).
    [[nodiscard]] static Tempo from_bpm(double bpm) noexcept;

    [[nodiscard]] constexpr std::int32_t hundredths_of_bpm() const noexcept { return hundredths_; }
    [[nodiscard]] constexpr double bpm() const noexcept { return hundredths_ / 100.0; }

    friend constexpr bool operator==(Tempo, Tempo) noexcept = default;

private:
    std::int32_t hundredths_ = default_hundredths_of_bpm;
};

// An exact position in musical time: whole ticks plus a fraction of a tick
// (TR-6). The fraction counts steps of 1 / TickRate::fraction_denominator(),
// which depends only on the sample rate, so a position stays exact across
// tempo changes. Positions compare correctly when their fractions share a
// denominator, that is, a sample rate.
struct TickPosition {
    Tick tick = 0;
    std::int64_t fraction = 0; // 0 <= fraction < denominator

    friend constexpr auto operator<=>(const TickPosition&, const TickPosition&) noexcept = default;
};

// Converts between samples and ticks at one sample rate and tempo, exactly.
//
// At h hundredths of a BPM and r samples a second, one sample is
// h * 80 640 / (6 000 * r) = (336 * h) / (25 * r) ticks: a ratio of whole
// numbers. A TickPosition keeps its fraction over the denominator 25 * r, so
// advancing it by any number of samples is integer arithmetic with no
// rounding, and playback never drifts however long it runs.
//
// Cheap to make and copy; safe on the audio thread.
class TickRate {
public:
    // sample_rate must be positive.
    constexpr TickRate(std::uint32_t sample_rate, Tempo tempo) noexcept
        : sample_rate_(sample_rate), tempo_(tempo),
          numerator_(std::int64_t{336} * tempo.hundredths_of_bpm()),
          denominator_(std::int64_t{25} * sample_rate)
    {
    }

    [[nodiscard]] constexpr std::uint32_t sample_rate() const noexcept { return sample_rate_; }
    [[nodiscard]] constexpr Tempo tempo() const noexcept { return tempo_; }

    // TickPosition::fraction counts steps of 1 / fraction_denominator() of a
    // tick at this sample rate.
    [[nodiscard]] constexpr std::int64_t fraction_denominator() const noexcept
    {
        return denominator_;
    }

    // How many ticks one sample lasts at this tempo: for placing audio that
    // follows the tempo, such as stretched clips (AUD-10).
    [[nodiscard]] constexpr double ticks_per_sample() const noexcept
    {
        return static_cast<double>(numerator_) / static_cast<double>(denominator_);
    }

    // The position `samples` samples (>= 0) after `from`.
    [[nodiscard]] TickPosition advance(TickPosition from, std::int64_t samples) const noexcept;

    // The position `samples` samples (>= 0) before tick `t`, from which `t` is
    // exactly that far. It may be before tick 0.
    [[nodiscard]] TickPosition before(Tick t, std::uint32_t samples) const noexcept;

    // How many samples after `from` an event at tick `t` sounds: the first
    // sample whose position is at or after t (TR-6). 0 if `from` is already at
    // or past t.
    [[nodiscard]] std::int64_t samples_until(TickPosition from, Tick t) const noexcept;

    // How many samples before `at` the event at tick `t` sounded, as samples_until() has it:
    // 0 if it does so there, or is yet to.
    [[nodiscard]] std::int64_t samples_since(Tick t, TickPosition at) const noexcept;

private:
    std::uint32_t sample_rate_;
    Tempo tempo_;
    std::int64_t numerator_;   // ticks per sample = numerator_ / denominator_
    std::int64_t denominator_;
};

} // namespace evenflow::engine
