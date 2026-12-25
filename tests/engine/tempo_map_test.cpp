// SPDX-License-Identifier: AGPL-3.0-or-later

// The table of a song's tempos and bars (TMP-1, TMP-2, TMP-8, ADR 0018).

#include <evenflow/engine/tempo_map.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <vector>

using namespace evenflow::engine;
using Catch::Approx;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;

Tempo bpm(double value)
{
    return Tempo::from_bpm(value);
}

// 120, from bar 2 up to 180 at bar 4, down at once to 90 at bar 5 and in a ramp to 60.
TempoMap song()
{
    return {{{.tick = 0, .tempo = bpm(120)},
             {.tick = bar, .tempo = bpm(120), .ramps = true},
             {.tick = 3 * bar, .tempo = bpm(180)},
             {.tick = 4 * bar, .tempo = bpm(90), .ramps = true},
             {.tick = 5 * bar + 100, .tempo = bpm(60)}},
            {{}}};
}

} // namespace

TEST_CASE("A ramp has the tempo of the place where each step of a 1/64 note begins",
          "[engine][TMP-1][TMP-2]")
{
    const TempoMap map = song();
    CHECK(map.tempo_at(-5) == bpm(120));
    CHECK(map.tempo_at(bar) == bpm(120));
    CHECK(map.tempo_at(bar + TempoMap::step - 1) == bpm(120));
    // 128 steps to 60 BPM more.
    CHECK(map.tempo_at(bar + TempoMap::step) == bpm(120.47));
    CHECK(map.tempo_at(2 * bar) == bpm(150));
    CHECK(map.tempo_at(3 * bar - 1) == bpm(179.53));
    CHECK(map.tempo_at(3 * bar) == bpm(180));
    CHECK(map.tempo_at(4 * bar - 1) == bpm(180));
    CHECK(map.tempo_at(4 * bar) == bpm(90));
    CHECK(map.tempo_at(5 * bar + 100) == bpm(60));
    CHECK(map.tempo_at(900 * bar) == bpm(60));

    CHECK(map.next_step(0) == bar);
    CHECK(map.next_step(bar) == bar + TempoMap::step);
    CHECK(map.next_step(3 * bar - 1) == 3 * bar);
    CHECK(map.next_step(5 * bar) == 5 * bar + 100); // the last step is shorter
    CHECK_FALSE(map.next_step(5 * bar + 100));
    CHECK_FALSE(TempoMap(bpm(100)).next_step(0));
}

TEST_CASE("The seconds of a song and its ticks lead to each other", "[engine][TMP-2]")
{
    const TempoMap map = song();
    CHECK(map.seconds_at(static_cast<double>(bar)) == Approx(2.0));
    // An even ramp over ticks takes as long as the mean of 1 / tempo.
    CHECK(map.seconds_at(3.0 * bar) == Approx(2.0 + 8.0 * std::log(1.5)).epsilon(0.001));
    CHECK(map.seconds_at(4.0 * bar) - map.seconds_at(3.0 * bar) == Approx(4.0 / 3.0));
    for (double tick = 0.0; tick < 7.0 * bar; tick += 12'345.6) {
        REQUIRE(map.tick_at(map.seconds_at(tick)) == Approx(tick).margin(1.0e-4));
    }
}

TEST_CASE("Samples along the song are counted as they are played", "[engine][TMP-2][TMP-3]")
{
    const TempoMap map = song();
    const SongRate along(48'000, map);
    // One sample after the other, each at the tempo of where it is.
    TickPosition at{.tick = 7};
    std::int64_t n = 0;
    std::optional<std::int64_t> at_two;
    while (at.tick < 6 * bar) {
        if (at.tick >= 2 * bar && !at_two) {
            at_two = n;
        }
        if (n % 9'973 == 0) {
            REQUIRE(std::abs(along.samples_since(7, at) - n) <= 1);
            if (n < 100'000) {
                REQUIRE(along.advance({.tick = 7}, n) == at);
            } else {
                REQUIRE(std::abs(along.advance({.tick = 7}, n).tick - at.tick) <= 4);
            }
        }
        at = TickRate(48'000, map.tempo_at(at.tick)).advance(at, 1);
        ++n;
    }
    REQUIRE(at_two);
    CHECK(along.samples_until({.tick = 7}, 2 * bar) == *at_two);
    CHECK(std::abs(along.samples_until({.tick = 7}, 6 * bar) - n) <= 1);

    // Asked only whether it is less than so many: the same below that, and that at least above.
    for (const std::int64_t limit : {1, 128, 24'000, 1'000'000}) {
        for (Tick t = 0; t < 6 * bar; t += 7'001) {
            const std::int64_t all = along.samples_until({.tick = 7}, t);
            const std::int64_t some = along.samples_until({.tick = 7}, t, limit);
            REQUIRE((all < limit ? some == all : some >= limit));
        }
    }

    // With one tempo it is TickRate.
    const TempoMap even(bpm(97.31));
    const SongRate same(44'100, even);
    CHECK_FALSE(same.changes());
    CHECK(same.advance({.tick = 3}, 1'000'000)
          == TickRate(44'100, bpm(97.31)).advance({.tick = 3}, 1'000'000));
}

TEST_CASE("Bars are counted from the last change of the time signature", "[engine][TMP-8]")
{
    const TempoMap map(
        {{}}, {{}, {.tick = 2 * bar + quarter, .signature = {.numerator = 3, .denominator = 4}},
               {.tick = 4 * bar, .signature = {.numerator = 7, .denominator = 8}}});
    const auto place = [&](Tick tick) { return bar_beat_tick(tick, map.meter_at(tick)); };
    CHECK(place(bar) == BarBeatTick{.bar = 2});
    CHECK(place(2 * bar) == BarBeatTick{.bar = 3});
    CHECK(place(2 * bar + quarter) == BarBeatTick{.bar = 4}); // the third was cut short
    CHECK(place(3 * bar) == BarBeatTick{.bar = 5});
    CHECK(place(4 * bar) == BarBeatTick{.bar = 7});
    CHECK(place(4 * bar + 7 * quarter / 2) == BarBeatTick{.bar = 8});
    CHECK(map.next_signature(0) == 2 * bar + quarter);
    CHECK(map.next_signature(2 * bar + quarter) == 4 * bar);
    CHECK_FALSE(map.next_signature(4 * bar));
}

TEST_CASE("Changes that are out of order are refused", "[engine][TMP-1][TMP-8]")
{
    const auto refused = [](const std::vector<TempoChange>& changes) {
        return changes_refusal(changes).has_value();
    };
    CHECK_FALSE(refused({{}}));
    CHECK_FALSE(refused({{}, {.tick = 1}}));
    CHECK(refused({}));
    CHECK(refused({{.tick = 1}}));
    CHECK(refused({{}, {.tick = 5}, {.tick = 5}}));
    CHECK(refused({{}, {.tick = last_tempo_tick + 1}}));
    const std::vector<SignatureChange> odd{
        {}, {.tick = bar, .signature = {.numerator = 4, .denominator = 3}}};
    CHECK(changes_refusal(odd));
}

TEST_CASE("Inserted and removed time takes tempo and bars along", "[engine][TMP-4][TED-16]")
{
    constexpr Tick beat = ticks_per_quarter_note;
    const TimeSignature three{.numerator = 3, .denominator = 4};
    const TempoMap map({{.tick = 0, .tempo = Tempo::from_bpm(100)},
                        {.tick = 8 * beat, .tempo = Tempo::from_bpm(100), .ramps = true},
                        {.tick = 16 * beat, .tempo = Tempo::from_bpm(140)}},
                       std::vector<SignatureChange>{{}, {.tick = 16 * beat, .signature = three}});
    // Wherever it is put in, each tick keeps its tempo, and what is put in has one.
    for (const Tick at : {Tick{0}, 4 * beat, 8 * beat, 11 * beat, 16 * beat, 20 * beat}) {
        CAPTURE(at / beat);
        const TempoMap longer = map.with_time_inserted(at, 6 * beat);
        REQUIRE_FALSE(changes_refusal(longer.tempos()));
        for (Tick tick = 0; tick < 24 * beat; tick += beat) {
            const Tick now = tick < at ? tick : tick + 6 * beat;
            // Within the rounding of a ramp that starts anew.
            CHECK(std::abs(longer.tempo_at(now).bpm() - map.tempo_at(tick).bpm()) < 0.02);
        }
        CHECK(longer.tempo_at(at + 5 * beat) == longer.tempo_at(at + beat));
        CHECK(longer.signatures().back().tick == (at <= 16 * beat ? 22 : 16) * beat);
        // Taken out again, it is as before.
        const TempoMap back = longer.with_time_removed(at, at + 6 * beat);
        REQUIRE_FALSE(changes_refusal(back.tempos()));
        CHECK(back.signatures() == map.signatures());
        for (Tick tick = 0; tick < 24 * beat; tick += beat) {
            CHECK(std::abs(back.tempo_at(tick).bpm() - map.tempo_at(tick).bpm()) < 0.02);
        }
    }
    // With what begins in it: the song goes on as it was there.
    const TempoMap shorter = map.with_time_removed(4 * beat, 18 * beat);
    CHECK(shorter.tempo_at(4 * beat - 1) == Tempo::from_bpm(100));
    CHECK(shorter.tempo_at(4 * beat) == Tempo::from_bpm(140));
    CHECK(shorter.signatures()
          == std::vector<SignatureChange>{{}, {.tick = 4 * beat, .signature = three}});
    CHECK(map.with_time_removed(0, 17 * beat).tempos()
          == std::vector<TempoChange>{{.tick = 0, .tempo = Tempo::from_bpm(140)}});
}
