// SPDX-License-Identifier: AGPL-3.0-or-later

// An LFO as it runs: smoothed, at its Level and Bias, held, and across edits.

#include <evenflow/engine/lfo_player.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;

namespace {

constexpr double frame_seconds = 1.0 / 48000.0;
constexpr std::size_t ramp = 100;
// A cycle is 4800 frames.
constexpr double rate = 10.0;
constexpr std::size_t cycle = 4800;

// At 125 BPM, so that a frame is 3.5 ticks.
constexpr double ticks_per_frame = 3.5;

// The transport, at a whole number of frames from tick 0.
struct At {
    std::size_t frame = 0;
    bool playing = false;
    bool starts = false;
};

// The next `frames` frames, in blocks of up to `block`.
std::vector<double> run(LfoPlayer& player, std::size_t frames, At at = {},
                        std::size_t block = 256)
{
    std::vector<double> all;
    while (all.size() < frames) {
        const double ticks = static_cast<double>(at.frame) * ticks_per_frame;
        player.start_block({.seconds_per_frame = frame_seconds,
                            .ticks_per_frame = ticks_per_frame,
                            .tick = static_cast<Tick>(ticks),
                            .into_tick = ticks - std::floor(ticks),
                            .playing = at.playing,
                            .starts = at.starts},
                           ramp);
        const std::size_t count = std::min(block, frames - all.size());
        for (std::size_t n = 0; n < count; ++n) {
            all.push_back(player.next());
        }
        at.frame += at.playing ? count : 0;
        at.starts = false;
    }
    return all;
}

// The player with the settings `lfo` in place of those it has.
LfoPlayer edited(const LfoPlayer& player, const Lfo& lfo)
{
    LfoPlayer after(lfo);
    after.take_over_from(player);
    return after;
}

double largest_step(const std::vector<double>& values)
{
    double largest = 0.0;
    for (std::size_t n = 1; n < values.size(); ++n) {
        largest = std::max(largest, std::abs(values[n] - values[n - 1]));
    }
    return largest;
}

} // namespace

TEST_CASE("Smooth turns a square's edges into slopes", "[engine][LFO-5]")
{
    const double smooth = GENERATE(0.1, 0.5, 1.0);
    LfoPlayer player({.waveform = LfoWaveform::square, .rate_hz = rate, .smooth = smooth});
    (void)run(player, cycle);
    const std::vector<double> values = run(player, cycle);
    // All the way takes that part of half a cycle, in a straight line.
    const double frames = smooth * 0.5 * static_cast<double>(cycle);
    CHECK(largest_step(values) == Approx(2.0 / frames));
    for (std::size_t n = 10; n < cycle; n += 10) {
        INFO("frame " << n);
        const bool up = n < cycle / 2;
        const double since = static_cast<double>(up ? n : n - cycle / 2);
        const double way = std::min(since / frames, 1.0) * 2.0;
        REQUIRE(values[n] == Approx(up ? way - 1.0 : 1.0 - way).margin(4.0 / frames));
    }
    CHECK(*std::ranges::max_element(values) == Approx(1.0).margin(4.0 / frames));
}

TEST_CASE("Smooth slews random steps, and leaves slow movement alone", "[engine][LFO-5]")
{
    LfoPlayer random({.waveform = LfoWaveform::random, .rate_hz = rate, .smooth = 0.25});
    const std::vector<double> values = run(random, 10 * cycle);
    CHECK(largest_step(values) <= 8.0 * 2.0 / static_cast<double>(cycle) + 1e-9);
    // It has arrived long before the cycle ends.
    for (std::uint64_t n = 0; n < 10; ++n) {
        CHECK(values[(n + 1) * cycle - 10]
              == Approx(lfo_output({.waveform = LfoWaveform::random}, 0.0, n)));
    }

    LfoPlayer plain({.waveform = LfoWaveform::triangle, .rate_hz = rate});
    LfoPlayer smooth({.waveform = LfoWaveform::triangle, .rate_hz = rate, .smooth = 1.0});
    const std::vector<double> expected = run(plain, 2 * cycle);
    const std::vector<double> smoothed = run(smooth, 2 * cycle);
    for (std::size_t n = 0; n < expected.size(); ++n) {
        REQUIRE(smoothed[n] == Approx(expected[n]).margin(1e-9));
    }
}

TEST_CASE("Hold freezes the output and lets it go on from there", "[engine][LFO-9]")
{
    const Lfo plain{.waveform = GENERATE(LfoWaveform::sine, LfoWaveform::random),
                    .rate_hz = rate,
                    .jitter = 0.5,
                    .smooth = 0.5};
    Lfo held = plain;
    held.hold = true;
    LfoPlayer straight(plain);
    LfoPlayer player(plain);
    const double last = run(player, 1000).back();
    (void)run(straight, 1000);

    player = edited(player, held);
    const std::vector<double> values = run(player, 3 * cycle);
    CHECK(std::ranges::all_of(values, [&](double value) { return value == last; }));

    // As if the time in between had not been.
    player = edited(player, plain);
    CHECK(run(player, cycle) == run(straight, cycle));
}

TEST_CASE("An LFO held from the start stays at its start", "[engine][LFO-9]")
{
    LfoPlayer player({.waveform = LfoWaveform::ramp_down, .rate_hz = rate, .hold = true});
    CHECK(std::ranges::all_of(run(player, cycle), [](double value) { return value == 1.0; }));
}

TEST_CASE("A held LFO keeps its output when its waveform changes, and goes over to it after",
          "[engine][LFO-9][RT-2]")
{
    const Lfo plain{.rate_hz = rate};
    Lfo held = plain;
    held.hold = true;
    Lfo other = held;
    other.waveform = LfoWaveform::square;
    other.jitter = 0.1;
    Lfo released = other;
    released.hold = false;

    LfoPlayer player(plain);
    const double last = run(player, 500).back();
    player = edited(player, held);
    player = edited(player, other);
    CHECK(std::ranges::all_of(run(player, cycle), [&](double value) { return value == last; }));
    player = edited(player, released);
    std::vector<double> values = run(player, ramp + 1);
    values.insert(values.begin(), last);
    CHECK(largest_step(values) < 2.5 / ramp);
    CHECK(values.back()
          == Approx(lfo_output(released, static_cast<double>(500 + ramp) / cycle, 0)).margin(1e-9));
}

TEST_CASE("An LFO's settings change without a step", "[engine][LFO-5][RT-2]")
{
    // Not far from its highest, where all of them make a difference.
    const Lfo plain{.waveform = LfoWaveform::triangle, .rate_hz = rate};
    Lfo changed = plain;
    SECTION("Jitter") { changed.jitter = 1.0; }
    LfoPlayer player(plain);
    std::vector<double> values{run(player, 1100).back()};
    player = edited(player, changed);
    const std::vector<double> after = run(player, ramp / 2);
    values.insert(values.end(), after.begin(), after.end());
    player = edited(player, plain);
    const std::vector<double> returned = run(player, 2 * ramp);
    values.insert(values.end(), returned.begin(), returned.end());
    CHECK(largest_step(values) < 2.5 / ramp);
    LfoPlayer straight(plain);
    CHECK(values.back() == Approx(run(straight, 1100 + ramp / 2 + 2 * ramp).back()));
}

TEST_CASE("Smooth comes off without a step", "[engine][LFO-5][RT-2]")
{
    Lfo lfo{.waveform = LfoWaveform::square, .rate_hz = rate, .smooth = 1.0};
    LfoPlayer player(lfo);
    // On its way down, with all of the way to go.
    std::vector<double> values{run(player, cycle / 2 + 200).back()};
    REQUIRE(values.back() > 0.5);
    lfo.smooth = 0.0;
    player = edited(player, lfo);
    const std::vector<double> after = run(player, ramp + 1);
    values.insert(values.end(), after.begin(), after.end());
    CHECK(largest_step(values) < 2.5 / ramp);
    CHECK(values.back() == -1.0);
}

// ---- In step with the transport (LFO-3, LFO-7) ----------------------------------

namespace {

// A cycle of 1/16: a quarter note is 23040 frames here.
constexpr LfoCycle sixteenth{.bars = 0, .note = 16};
constexpr std::size_t sixteenth_frames = 5760;

Lfo synced(LfoWaveform waveform, const LfoCycle& length = sixteenth)
{
    return {.waveform = waveform, .synced = true, .cycle = length};
}

} // namespace

TEST_CASE("A synced LFO's cycle takes its note value or bars", "[engine][LFO-3]")
{
    const Tick bar = TimeSignature{.numerator = 3, .denominator = 4}.ticks_per_bar();
    const Tick quarter = ticks_per_quarter_note;
    CHECK(LfoCycle{}.ticks(bar) == 3 * quarter);
    CHECK(LfoCycle{.bars = 8}.ticks(bar) == 24 * quarter);
    CHECK(LfoCycle{.bars = 0, .note = 2}.ticks(bar) == 2 * quarter);
    CHECK(LfoCycle{.bars = 0, .note = 4, .feel = NoteFeel::dotted}.ticks(bar) == quarter * 3 / 2);
    CHECK(LfoCycle{.bars = 0, .note = 8, .feel = NoteFeel::triplet}.ticks(bar) == quarter / 3);
    CHECK(LfoCycle{.bars = 0, .note = 64}.ticks(bar) == quarter / 16);
    // All of them come out whole.
    for (const auto& [length, word] : lfo_cycle_words) {
        INFO(word);
        if (length.feel == NoteFeel::triplet) {
            CHECK(length.ticks(bar) * 3 * length.note == 8 * quarter);
        } else if (length.feel == NoteFeel::dotted) {
            CHECK(length.ticks(bar) * length.note == 6 * quarter);
        }
    }
}

TEST_CASE("A synced LFO's edges are on the frames of the beat", "[engine][LFO-3][LFO-7]")
{
    const std::size_t block = GENERATE(64U, 250U, 4096U);
    LfoPlayer player(synced(LfoWaveform::square));
    const std::vector<double> values =
        run(player, 20 * sixteenth_frames, {.playing = true, .starts = true}, block);
    for (std::size_t n = 0; n < values.size(); ++n) {
        const bool high = n % sixteenth_frames < sixteenth_frames / 2;
        INFO("frame " << n);
        REQUIRE(values[n] == (high ? 1.0 : -1.0));
    }
}

TEST_CASE("A synced LFO is where the transport is, whatever came before", "[engine][LFO-7]")
{
    const Lfo lfo = synced(GENERATE(LfoWaveform::ramp_up, LfoWaveform::random));
    LfoPlayer through(lfo);
    const std::vector<double> whole =
        run(through, 4 * sixteenth_frames, {.playing = true, .starts = true});

    // Stopped in the middle for a while, it stands still and then goes on.
    LfoPlayer stopping(lfo);
    constexpr std::size_t stop = sixteenth_frames + 1000;
    (void)run(stopping, stop, {.playing = true, .starts = true});
    for (const double value : run(stopping, 3000, {.frame = stop})) {
        REQUIRE(value == Approx(whole[stop]).margin(1e-6));
    }
    const std::vector<double> rest = run(stopping, whole.size() - stop,
                                         {.frame = stop, .playing = true, .starts = true});
    for (std::size_t n = 0; n < rest.size(); ++n) {
        REQUIRE(rest[n] == Approx(whole[stop + n]).margin(1e-6));
    }

    // Played from somewhere else, it is there from the first frame.
    const std::vector<double> again =
        run(stopping, 100, {.frame = 2 * sixteenth_frames + 70, .playing = true, .starts = true});
    for (std::size_t n = 0; n < again.size(); ++n) {
        REQUIRE(again[n] == Approx(whole[2 * sixteenth_frames + 70 + n]).margin(1e-6));
    }
}

TEST_CASE("A synced LFO goes over to where the stopped transport goes", "[engine][LFO-7][RT-2]")
{
    LfoPlayer player(synced(LfoWaveform::ramp_up));
    std::vector<double> values{
        run(player, sixteenth_frames - 100, {.playing = true, .starts = true}).back()};
    const std::vector<double> back = run(player, ramp + 1);
    values.insert(values.end(), back.begin(), back.end());
    CHECK(largest_step(values) < 2.5 / ramp);
    CHECK(values.back() == Approx(-1.0).margin(1e-6));
}

TEST_CASE("An LFO's cycle starts at its Phase", "[engine][LFO-7]")
{
    const double degrees = GENERATE(0.0, 90.0, 270.0, 360.0);
    const At start{.playing = true, .starts = true};
    const std::size_t shift = static_cast<std::size_t>(degrees) % 360;

    Lfo lfo = synced(LfoWaveform::triangle);
    LfoPlayer plain(lfo);
    const std::vector<double> whole = run(plain, 3 * sixteenth_frames, start);
    lfo.phase_degrees = degrees;
    LfoPlayer player(lfo);
    const std::vector<double> values = run(player, sixteenth_frames, start);
    for (std::size_t n = 0; n < values.size(); n += 7) {
        REQUIRE(values[n]
                == Approx(whole[n + shift * sixteenth_frames / 360]).margin(1e-6));
    }

    lfo.synced = false;
    lfo.rate_hz = rate;
    LfoPlayer free(lfo);
    CHECK(run(free, 1).front() == Approx(whole[shift * sixteenth_frames / 360]).margin(1e-6));
}

TEST_CASE("An LFO changes its Phase and what it goes by without a step",
          "[engine][LFO-3][LFO-7][RT-2]")
{
    Lfo before{.waveform = LfoWaveform::triangle, .rate_hz = rate};
    before.synced = GENERATE(false, true);
    before.cycle = sixteenth;
    Lfo after = before;
    SECTION("Phase") { after.phase_degrees = 180.0; }
    SECTION("Sync") { after.synced = !before.synced; }
    SECTION("Cycle") { after.cycle = {.bars = 2}; }
    SECTION("Rate") { after.rate_hz = 40.0; }
    LfoPlayer player(before);
    std::vector<double> values{
        run(player, 8 * sixteenth_frames + 1300, {.playing = true, .starts = true}).back()};
    player = edited(player, after);
    const std::vector<double> rest =
        run(player, 4 * ramp, {.frame = 8 * sixteenth_frames + 1300, .playing = true});
    values.insert(values.end(), rest.begin(), rest.end());
    CHECK(largest_step(values) < 2.5 / ramp);
    if (after.synced) {
        LfoPlayer there(after);
        CHECK(values.back()
              == Approx(run(there, 4 * ramp,
                            {.frame = 8 * sixteenth_frames + 1300, .playing = true})
                            .back())
                     .margin(1e-6));
    }
}

TEST_CASE("A synced LFO let go of goes over to where the transport is", "[engine][LFO-9][LFO-7]")
{
    const Lfo lfo = synced(LfoWaveform::triangle);
    Lfo held = lfo;
    held.hold = true;
    LfoPlayer player(lfo);
    const double last = run(player, 1200, {.playing = true, .starts = true}).back();
    player = edited(player, held);
    for (const double value : run(player, 5000, {.frame = 1200, .playing = true})) {
        REQUIRE(value == last);
    }
    player = edited(player, lfo);
    std::vector<double> values = run(player, 1000, {.frame = 6200, .playing = true});
    values.insert(values.begin(), last);
    CHECK(largest_step(values) < 2.5 / ramp);
    LfoPlayer there(lfo);
    CHECK(values.back()
          == Approx(run(there, 1000, {.frame = 6200, .playing = true}).back()).margin(1e-6));
}

// ---- Retrigger (LFO-8) ------------------------------------------------------------

TEST_CASE("A free LFO starts again with the transport and when retriggered", "[engine][LFO-8]")
{
    const Lfo lfo{.waveform = GENERATE(LfoWaveform::sine, LfoWaveform::random),
                  .rate_hz = rate,
                  .phase_degrees = 90.0,
                  .jitter = 0.25};
    LfoPlayer fresh(lfo);
    const std::vector<double> expected = run(fresh, 2 * cycle);
    LfoPlayer player(lfo);
    (void)run(player, cycle + 1700);
    SECTION("the transport starts")
    {
        CHECK(run(player, 2 * cycle, {.frame = 900, .playing = true, .starts = true}) == expected);
    }
    SECTION("retriggered")
    {
        player.retrigger();
        CHECK(run(player, 2 * cycle) == expected);
    }
}

TEST_CASE("Retrigger leaves a synced LFO with the transport and a held one where it is",
          "[engine][LFO-8][LFO-9]")
{
    LfoPlayer follows(synced(LfoWaveform::triangle));
    LfoPlayer same = follows;
    (void)run(follows, 1000, {.playing = true, .starts = true});
    (void)run(same, 1000, {.playing = true, .starts = true});
    follows.retrigger();
    CHECK(run(follows, 1000, {.frame = 1000, .playing = true})
          == run(same, 1000, {.frame = 1000, .playing = true}));

    const Lfo plain{.rate_hz = rate};
    Lfo held = plain;
    held.hold = true;
    LfoPlayer player(plain);
    const double last = run(player, 1000).back();
    player = edited(player, held);
    player.retrigger();
    for (const double value : run(player, 500, {.playing = true, .starts = true})) {
        REQUIRE(value == last);
    }
}

TEST_CASE("Smooth slews a retriggered LFO's jump", "[engine][LFO-5][LFO-8]")
{
    LfoPlayer player({.waveform = LfoWaveform::ramp_up, .rate_hz = rate, .smooth = 0.5});
    std::vector<double> values{run(player, cycle - 300).back()};
    player.retrigger();
    const std::vector<double> after = run(player, cycle / 2);
    values.insert(values.end(), after.begin(), after.end());
    CHECK(largest_step(values) <= 8.0 / static_cast<double>(cycle) + 1e-9);
}

TEST_CASE("An LFO gives the same outputs one by one and many at a time", "[engine][LFO-3][LFO-5]")
{
    Lfo lfo{.waveform = GENERATE(LfoWaveform::sine, LfoWaveform::triangle, LfoWaveform::ramp_up,
                                 LfoWaveform::ramp_down, LfoWaveform::square, LfoWaveform::random),
            .rate_hz = 37.0,
            .phase_degrees = 100.0};
    SECTION("plain") {}
    SECTION("shaped, in steps") { lfo.shape = 0.4, lfo.steps = 5; }
    SECTION("with jitter") { lfo.jitter = 0.3; }
    SECTION("smooth") { lfo.smooth = 0.5; }
    LfoPlayer one(lfo);
    LfoPlayer many(lfo);
    bool same = true;
    for (const std::size_t frames : {1U, 7U, 256U, 100U, 3000U}) {
        if (frames == 100U) { // an edit, which both go over to
            lfo.shape = lfo.shape == 0.0 ? 0.2 : 0.0;
            one.change(lfo);
            many.change(lfo);
        }
        const ModulationTime time{.seconds_per_frame = frame_seconds};
        one.start_block(time, ramp);
        many.start_block(time, ramp);
        std::vector<double> outputs(frames);
        many.run(outputs);
        for (const double output : outputs) {
            same = same && output == one.next();
        }
    }
    CHECK(same);
}

TEST_CASE("An LFO's sine is exact", "[engine][LFO-3]")
{
    double furthest = 0.0;
    for (int n = 0; n < 10'000; ++n) {
        const double phase = n / 10'000.0;
        furthest = std::max(furthest, std::abs(lfo_output({}, phase, 0)
                                               - std::sin(2.0 * std::numbers::pi * phase)));
    }
    CHECK(furthest < 2.0e-15);
    CHECK(lfo_output({}, 0.25, 0) == 1.0);
    CHECK(lfo_output({}, 0.75, 0) == -1.0);
}
