// SPDX-License-Identifier: AGPL-3.0-or-later

// An LFO as it runs: smoothed, at its Level and Bias, held, and across edits.

#include <evenflow/engine/lfo_player.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;

namespace {

constexpr double frame_seconds = 1.0 / 48000.0;
constexpr std::size_t ramp = 100;
// A cycle is 4800 frames.
constexpr double rate = 10.0;
constexpr std::size_t cycle = 4800;

// The next `frames` frames, in blocks.
std::vector<double> run(LfoPlayer& player, std::size_t frames)
{
    std::vector<double> all;
    while (all.size() < frames) {
        player.start_block(frame_seconds, ramp);
        for (std::size_t n = std::min<std::size_t>(256, frames - all.size()); n > 0; --n) {
            all.push_back(player.next());
        }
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

TEST_CASE("Level scales the output and Bias shifts it, within its range", "[engine][LFO-6]")
{
    const Lfo plain{.waveform = LfoWaveform::triangle, .rate_hz = rate};
    Lfo changed = plain;
    changed.level = 0.5;
    changed.bias = GENERATE(0.0, 0.25, -1.0);
    LfoPlayer one(plain);
    LfoPlayer other(changed);
    const std::vector<double> expected = run(one, cycle);
    const std::vector<double> values = run(other, cycle);
    for (std::size_t n = 0; n < cycle; ++n) {
        REQUIRE(values[n]
                == Approx(std::clamp(0.5 * expected[n] + changed.bias, -1.0, 1.0)).margin(1e-12));
    }

    Lfo none = plain;
    none.level = 0.0;
    LfoPlayer still(none);
    CHECK(std::ranges::all_of(run(still, cycle), [](double value) { return value == 0.0; }));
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

TEST_CASE("An LFO's settings change without a step", "[engine][LFO-5][LFO-6][RT-2]")
{
    // Not far from its highest, where all of them make a difference.
    const Lfo plain{.waveform = LfoWaveform::triangle, .rate_hz = rate};
    Lfo changed = plain;
    SECTION("Jitter") { changed.jitter = 1.0; }
    SECTION("Level") { changed.level = 0.0; }
    SECTION("Bias") { changed.bias = -1.0; }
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
