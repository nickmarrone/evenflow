// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/musical_time.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstdint>

using evenflow::engine::Tempo;
using evenflow::engine::Tick;
using evenflow::engine::TickPosition;
using evenflow::engine::TickRate;
using evenflow::engine::ticks_per_quarter_note;

namespace {

constexpr std::int64_t seconds_per_hour = 3600;

// The exact position `samples` samples after tick 0, worked out from first
// principles rather than from TickRate's own arithmetic: at h hundredths of a
// BPM, a second holds h / 100 / 60 quarter notes, so a sample at rate r is
// h * 80 640 / (6 000 * r) ticks. Returned as whole ticks plus a remainder
// over `denominator`.
struct ExactTicks {
    std::int64_t whole;
    std::int64_t remainder;
    std::int64_t denominator;
};

ExactTicks exact_ticks_after(std::int64_t samples, std::uint32_t sample_rate, Tempo tempo)
{
    const std::int64_t numerator =
        samples * tempo.hundredths_of_bpm() * ticks_per_quarter_note;
    const std::int64_t denominator = std::int64_t{6'000} * sample_rate;
    return {numerator / denominator, numerator % denominator, denominator};
}

bool matches(const TickPosition& position, const TickRate& rate, const ExactTicks& exact)
{
    // Equal fractions: fraction / D == remainder / denominator.
    return position.tick == exact.whole
           && position.fraction * exact.denominator
                  == exact.remainder * rate.fraction_denominator();
}

} // namespace

TEST_CASE("Tempo defaults to 120 BPM", "[engine][TR-4]")
{
    CHECK(Tempo{}.hundredths_of_bpm() == 12'000);
    CHECK(Tempo{}.bpm() == 120.0);
}

TEST_CASE("Tempo is kept between 20 and 999 BPM in steps of 0.01 BPM", "[engine][TR-4]")
{
    CHECK(Tempo::from_bpm(20.0).hundredths_of_bpm() == 2'000);
    CHECK(Tempo::from_bpm(999.0).hundredths_of_bpm() == 99'900);
    CHECK(Tempo::from_bpm(19.99).hundredths_of_bpm() == 2'000);
    CHECK(Tempo::from_bpm(1'000.0).hundredths_of_bpm() == 99'900);
    CHECK(Tempo::from_bpm(0.0).hundredths_of_bpm() == 2'000);
    CHECK(Tempo::from_bpm(-5.0).hundredths_of_bpm() == 2'000);

    // 0.01 BPM steps are exact; finer values round to the nearest step.
    CHECK(Tempo::from_bpm(133.33).hundredths_of_bpm() == 13'333);
    CHECK(Tempo::from_bpm(133.334).hundredths_of_bpm() == 13'333);
    CHECK(Tempo::from_bpm(133.336).hundredths_of_bpm() == 13'334);
    CHECK(Tempo::from_bpm(20.01).hundredths_of_bpm() == 2'001);
    CHECK(Tempo::from_bpm(998.99).hundredths_of_bpm() == 99'899);
    CHECK(Tempo::from_bpm(133.33).bpm() == 133.33);

    CHECK(Tempo::from_hundredths_of_bpm(1).hundredths_of_bpm() == 2'000);
    CHECK(Tempo::from_hundredths_of_bpm(100'000).hundredths_of_bpm() == 99'900);
    CHECK(Tempo::from_hundredths_of_bpm(13'333) == Tempo::from_bpm(133.33));
}

TEST_CASE("Ticks advance with samples without drift over an hour at extreme tempos",
          "[engine][TR-4][TR-6][ADR-0006]")
{
    const std::uint32_t sample_rate = GENERATE(44'100u, 48'000u, 96'000u);
    const Tempo tempo = GENERATE(Tempo::from_bpm(20.0), Tempo::from_bpm(999.0),
                                 Tempo::from_bpm(133.33));
    // A power of two, and a size that never lines up with a second.
    const std::int64_t block = GENERATE(512, 333);
    CAPTURE(sample_rate, tempo.hundredths_of_bpm(), block);

    const TickRate rate(sample_rate, tempo);
    const std::int64_t hour = seconds_per_hour * sample_rate;

    TickPosition position;
    std::int64_t done = 0;
    std::int64_t mismatches = 0;
    while (done < hour) {
        const std::int64_t frames = std::min(block, hour - done);
        position = rate.advance(position, frames);
        done += frames;
        if (!matches(position, rate, exact_ticks_after(done, sample_rate, tempo))) {
            ++mismatches;
        }
    }
    CHECK(mismatches == 0);

    // An hour at h hundredths of a BPM is exactly h * 0.6 quarter notes.
    const Tick hour_of_ticks =
        tempo.hundredths_of_bpm() * std::int64_t{60} * ticks_per_quarter_note / 100;
    CHECK(position.tick == hour_of_ticks);
    CHECK(position.fraction == 0);
    // And converting back lands on the very same sample.
    CHECK(rate.samples_until(TickPosition{}, hour_of_ticks) == hour);
}

TEST_CASE("Every beat of an hour converts to the first sample at or after it",
          "[engine][TR-4][TR-6][ADR-0006]")
{
    const std::uint32_t sample_rate = GENERATE(44'100u, 48'000u, 96'000u);
    const Tempo tempo = GENERATE(Tempo::from_bpm(20.0), Tempo::from_bpm(999.0),
                                 Tempo::from_bpm(133.33));
    CAPTURE(sample_rate, tempo.hundredths_of_bpm());
    const TickRate rate(sample_rate, tempo);

    // A beat is 6 000 * r / h samples; beat n starts on the first sample at or
    // after n of those, that is ceil(n * 6 000 * r / h).
    const std::int64_t beats_per_hour = tempo.hundredths_of_bpm() * std::int64_t{60} / 100;
    const std::int64_t samples_per_beat_numerator = std::int64_t{6'000} * sample_rate;
    std::int64_t mismatches = 0;
    for (std::int64_t beat = 0; beat <= beats_per_hour; ++beat) {
        const std::int64_t numerator = beat * samples_per_beat_numerator;
        const std::int64_t expected = (numerator + tempo.hundredths_of_bpm() - 1)
                                      / tempo.hundredths_of_bpm();
        if (rate.samples_until(TickPosition{}, beat * ticks_per_quarter_note) != expected) {
            ++mismatches;
        }
    }
    CHECK(mismatches == 0);
}

TEST_CASE("Converting a sample to ticks and back finds the same sample",
          "[engine][TR-6][ADR-0006]")
{
    const std::uint32_t sample_rate = GENERATE(44'100u, 48'000u, 96'000u);
    const Tempo tempo = GENERATE(Tempo::from_bpm(20.0), Tempo::from_bpm(999.0));
    CAPTURE(sample_rate, tempo.hundredths_of_bpm());
    const TickRate rate(sample_rate, tempo);
    const std::int64_t hour = seconds_per_hour * sample_rate;

    // Samples at the start and at the end of an hour.
    std::int64_t failures = 0;
    for (const std::int64_t first : {std::int64_t{0}, hour - 5'000}) {
        for (std::int64_t sample = first; sample < first + 5'000; ++sample) {
            const TickPosition position = rate.advance(TickPosition{}, sample);
            // The sample's own tick starts at or before it, the next tick after.
            const std::int64_t back = rate.samples_until(TickPosition{}, position.tick);
            const std::int64_t next = rate.samples_until(TickPosition{}, position.tick + 1);
            const bool exact_hit = position.fraction == 0;
            if (back > sample || next <= sample || (exact_hit && back != sample)) {
                ++failures;
            }
        }
    }
    CHECK(failures == 0);
}

TEST_CASE("An event at tick t falls on the first sample at or after t", "[engine][TR-6]")
{
    const std::uint32_t sample_rate = GENERATE(44'100u, 48'000u, 96'000u);
    const Tempo tempo = GENERATE(Tempo::from_bpm(20.0), Tempo::from_bpm(120.0),
                                 Tempo::from_bpm(999.0), Tempo::from_bpm(97.13));
    CAPTURE(sample_rate, tempo.hundredths_of_bpm());
    const TickRate rate(sample_rate, tempo);

    // From a position with a fraction, partway through the hour.
    const TickPosition from = rate.advance(TickPosition{}, 1'234'567);
    REQUIRE(from.fraction != 0);

    std::int64_t failures = 0;
    for (Tick t = from.tick - 3; t < from.tick + 20'000; ++t) {
        const std::int64_t sample = rate.samples_until(from, t);
        const bool at_or_after = rate.advance(from, sample) >= TickPosition{t, 0};
        const bool first = sample == 0 || rate.advance(from, sample - 1) < TickPosition{t, 0};
        if (sample < 0 || !at_or_after || !first) {
            ++failures;
        }
    }
    CHECK(failures == 0);
}

TEST_CASE("A position samples before a tick reaches it on that sample", "[engine][TR-6]")
{
    const Tempo tempo = GENERATE(Tempo::from_bpm(20.0), Tempo::from_bpm(120.0),
                                 Tempo::from_bpm(999.0), Tempo::from_bpm(97.13));
    const TickRate rate(44'100, tempo);
    for (const Tick tick : {Tick{0}, Tick{3'360}, 100'000 * ticks_per_quarter_note}) {
        for (const std::uint32_t samples : {0u, 1u, 63u, 8'191u}) {
            CAPTURE(tempo.hundredths_of_bpm(), tick, samples);
            const TickPosition from = rate.before(tick, samples);
            CHECK(from.fraction >= 0);
            CHECK(from.fraction < rate.fraction_denominator());
            CHECK(rate.advance(from, samples) == TickPosition{tick, 0});
            CHECK(rate.samples_until(from, tick) == samples);
        }
    }
}

TEST_CASE("A tick that falls exactly on a sample sounds on that sample", "[engine][TR-6]")
{
    // At 120 BPM and 48 kHz a quarter note is exactly 24 000 samples.
    const TickRate rate(48'000, Tempo{});

    CHECK(rate.samples_until(TickPosition{}, ticks_per_quarter_note) == 24'000);
    CHECK(rate.advance(TickPosition{}, 24'000) == TickPosition{ticks_per_quarter_note, 0});
    CHECK(rate.samples_until(TickPosition{}, ticks_per_quarter_note + 1) == 24'001);
    CHECK(rate.samples_until(TickPosition{}, 0) == 0);
}

TEST_CASE("Positions stay exact far from the start", "[engine][TR-6][ADR-0006]")
{
    // Thirty days at the highest rate and tempo, in one step and back.
    const std::uint32_t sample_rate = 192'000;
    const Tempo tempo = Tempo::from_bpm(999.0);
    const TickRate rate(sample_rate, tempo);
    const std::int64_t samples = std::int64_t{30} * 24 * seconds_per_hour * sample_rate;
    const Tick ticks = std::int64_t{30} * 24 * tempo.hundredths_of_bpm() * 60
                       * ticks_per_quarter_note / 100;

    CHECK(rate.advance(TickPosition{}, samples) == TickPosition{ticks, 0});
    CHECK(rate.samples_until(TickPosition{}, ticks) == samples);
    CHECK(rate.samples_until(TickPosition{ticks, 0}, ticks + 1) == 1);
}

TEST_CASE("A tempo change keeps the position exact", "[engine][TR-4][TR-6]")
{
    // The fraction's denominator depends only on the sample rate, so one
    // position carries over to any tempo unchanged.
    const TickRate slow(48'000, Tempo::from_bpm(20.0));
    const TickRate fast(48'000, Tempo::from_bpm(999.0));
    REQUIRE(slow.fraction_denominator() == fast.fraction_denominator());

    // 1 001 samples at 20 BPM, then 999 at 999 BPM, in exact ticks:
    // 1 001 * 2 000 * 80 640 / 288 000 000 + 999 * 99 900 * 80 640 / 288 000 000.
    TickPosition position = slow.advance(TickPosition{}, 1'001);
    position = fast.advance(position, 999);
    const std::int64_t numerator = (std::int64_t{1'001} * 2'000 + std::int64_t{999} * 99'900)
                                   * ticks_per_quarter_note;
    const std::int64_t denominator = std::int64_t{6'000} * 48'000;
    CHECK(position.tick == numerator / denominator);
    CHECK(position.fraction * denominator
          == (numerator % denominator) * fast.fraction_denominator());
}

TEST_CASE("A tick reads as bars, beats and ticks, counted from 1", "[engine][UI-2][TR-5]")
{
    using evenflow::engine::bar_beat_tick;
    using evenflow::engine::BarBeatTick;
    using evenflow::engine::TimeSignature;
    constexpr Tick beat = ticks_per_quarter_note;
    constexpr TimeSignature four_four{4, 4};

    CHECK(bar_beat_tick(0, four_four) == BarBeatTick{1, 1, 0});
    CHECK(bar_beat_tick(1, four_four) == BarBeatTick{1, 1, 1});
    CHECK(bar_beat_tick(beat - 1, four_four) == BarBeatTick{1, 1, beat - 1});
    CHECK(bar_beat_tick(beat, four_four) == BarBeatTick{1, 2, 0});
    CHECK(bar_beat_tick(4 * beat, four_four) == BarBeatTick{2, 1, 0});
    CHECK(bar_beat_tick(4 * beat * 99 + 3 * beat + 7, four_four) == BarBeatTick{100, 4, 7});
    CHECK(bar_beat_tick(3 * beat, TimeSignature{3, 4}) == BarBeatTick{2, 1, 0});
    // The beat is a 1/denominator note.
    CHECK(bar_beat_tick(3 * beat, TimeSignature{6, 8}) == BarBeatTick{2, 1, 0});
    CHECK(bar_beat_tick(3 * beat, TimeSignature{3, 8}) == BarBeatTick{3, 1, 0});
    CHECK(bar_beat_tick(beat / 4 * 5 + 2, TimeSignature{4, 16}) == BarBeatTick{2, 2, 2});
    CHECK(bar_beat_tick(7 * beat, TimeSignature{1, 2}) == BarBeatTick{4, 1, beat});
}

TEST_CASE("A time signature is 1 to 99 over 1, 2, 4, 8 or 16, default 4/4", "[engine][TR-5]")
{
    using evenflow::engine::TimeSignature;
    constexpr Tick beat = ticks_per_quarter_note;

    CHECK(TimeSignature{} == TimeSignature{4, 4});
    CHECK(TimeSignature{1, 1}.valid());
    CHECK(TimeSignature{99, 16}.valid());
    CHECK_FALSE(TimeSignature{0, 4}.valid());
    CHECK_FALSE(TimeSignature{100, 4}.valid());
    CHECK_FALSE(TimeSignature{4, 3}.valid());
    CHECK_FALSE(TimeSignature{4, 32}.valid());
    CHECK_FALSE(TimeSignature{4, 0}.valid());

    CHECK(TimeSignature{4, 4}.ticks_per_beat() == beat);
    CHECK(TimeSignature{6, 8}.ticks_per_beat() == beat / 2);
    CHECK(TimeSignature{3, 16}.ticks_per_beat() == beat / 4);
    CHECK(TimeSignature{3, 2}.ticks_per_beat() == 2 * beat);
    CHECK(TimeSignature{1, 1}.ticks_per_bar() == 4 * beat);
    CHECK(TimeSignature{7, 8}.ticks_per_bar() == 7 * beat / 2);
}
