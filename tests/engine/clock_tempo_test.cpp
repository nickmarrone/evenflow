// SPDX-License-Identifier: AGPL-3.0-or-later

// The tempo told from the clocks of a MIDI clock source (SYNC-11).

#include <evenflow/engine/clock_tempo.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <random>
#include <utility>

using Catch::Approx;
using evenflow::engine::ClockTempo;
using evenflow::engine::Tempo;

namespace {

constexpr double rate = 48'000.0;

// A clock source with a tempo that can change, and clocks that come off their
// time by what `jitter` says, in seconds.
struct Source {
    Source() { follower.prepare(rate); }

    // Sends the clocks of `beats` quarter notes at `bpm`.
    void play(double bpm, double beats)
    {
        const int clocks = static_cast<int>(std::lround(beats * 24.0));
        for (int n = 0; n < clocks; ++n) {
            last = std::max(last, static_cast<std::int64_t>(std::llround((time + jitter()) * rate)));
            follower.clock(last);
            time += 60.0 / (24.0 * bpm);
            if (follower.tempo()) {
                lowest = std::min(lowest, follower.tempo()->bpm());
                highest = std::max(highest, follower.tempo()->bpm());
            }
        }
    }
    void measure() { lowest = 1e9, highest = 0.0; }
    [[nodiscard]] double tempo() const { return follower.tempo().value().bpm(); }

    ClockTempo follower;
    std::function<double()> jitter = [] { return 0.0; };
    double time = 1.0;
    std::int64_t last = 0;
    double lowest = 1e9;
    double highest = 0.0;
};

// Clocks off by anything up to `most` seconds either way, always the same ones.
std::function<double()> jitter_up_to(double most, unsigned seed)
{
    return [most, random = std::minstd_rand(seed)]() mutable {
        return most * (2.0 * static_cast<double>(random() % 10'001) / 10'000.0 - 1.0);
    };
}

} // namespace

TEST_CASE("A steady clock gives its tempo", "[engine][SYNC-10][SYNC-11]")
{
    const double bpm = GENERATE(20.0, 59.97, 90.0, 120.0, 133.33, 174.0, 300.0, 999.0);
    CAPTURE(bpm);
    Source source;
    CHECK_FALSE(source.follower.tempo().has_value());
    source.play(bpm, 0.25);
    CHECK(source.tempo() == Approx(bpm).epsilon(0.002));
    source.play(bpm, 4.0);
    CHECK(source.tempo() == Approx(bpm).epsilon(1e-4).margin(0.0151));
    source.measure();
    source.play(bpm, 200.0);
    CHECK(source.highest - source.lowest < 0.0151);
}

TEST_CASE("A jump of the tempo is followed within two beats", "[engine][SYNC-11]")
{
    const auto [from, to] = GENERATE(std::pair{120.0, 90.0}, std::pair{90.0, 120.0},
                                     std::pair{120.0, 60.0}, std::pair{60.0, 180.0},
                                     std::pair{120.0, 121.0}, std::pair{174.0, 170.0});
    CAPTURE(from, to);
    Source source;
    SECTION("exactly, from a clock on time")
    {
        source.play(from, 16.0);
        source.play(to, 2.0);
        source.measure();
        source.play(to, 16.0);
        CHECK(source.lowest == Approx(to).margin(0.0151));
        CHECK(source.highest == Approx(to).margin(0.0151));
    }
    SECTION("closely, from one that is up to 1 ms off")
    {
        source.jitter = jitter_up_to(0.001, GENERATE(1u, 2u, 3u, 4u, 5u));
        source.play(from, 16.0);
        source.play(to, 2.0);
        source.measure();
        source.play(to, 16.0);
        CHECK(source.lowest == Approx(to).epsilon(0.004));
        CHECK(source.highest == Approx(to).epsilon(0.004));
    }
}

TEST_CASE("Jitter does not move the tempo", "[engine][SYNC-11]")
{
    const double most = GENERATE(0.0005, 0.001, 0.002, 0.005);
    const unsigned seed = GENERATE(1u, 2u, 3u, 4u);
    CAPTURE(most, seed);
    Source source;
    source.jitter = jitter_up_to(most, seed);
    source.play(120.0, 8.0);
    source.measure();
    source.play(120.0, 1200.0); // ten minutes
    // 1 ms moves a single clock's tempo by 5 %.
    CHECK(source.lowest == Approx(120.0).margin(240.0 * most));
    CHECK(source.highest == Approx(120.0).margin(240.0 * most));
}

TEST_CASE("Clocks that come in bursts, a block at a time, give a steady tempo",
          "[engine][SYNC-11]")
{
    const double block = GENERATE(64.0, 256.0, 1024.0) / rate;
    CAPTURE(block);
    Source source;
    source.jitter = [&] { return std::ceil(source.time / block) * block - source.time; };
    source.play(125.0, 16.0);
    source.measure();
    source.play(125.0, 400.0);
    CHECK(source.lowest == Approx(125.0).epsilon(0.015));
    CHECK(source.highest == Approx(125.0).epsilon(0.015));
}

TEST_CASE("A tempo that moves slowly is followed about a beat behind", "[engine][SYNC-11]")
{
    Source source;
    source.play(120.0, 8.0);
    // 60 BPM more within 32 beats.
    for (int n = 0; n < 32 * 24; ++n) {
        const double bpm = 120.0 + 60.0 * n / (32.0 * 24.0);
        source.play(bpm, 1.0 / 24.0);
        CHECK(source.tempo() == Approx(bpm).margin(60.0 / 32.0 * 1.5));
    }
}

TEST_CASE("The tempo stays while the clock pauses", "[engine][SYNC-11]")
{
    Source source;
    source.play(120.0, 8.0);
    source.time += 5.0;
    source.play(90.0, 3.0 / 24.0);
    CHECK(source.tempo() == 120.0);
    source.play(90.0, 0.25);
    CHECK(source.tempo() == Approx(90.0).epsilon(0.002));
}

TEST_CASE("Preparing forgets the tempo, and a tempo has its limits", "[engine][SYNC-10][TR-4]")
{
    Source source;
    source.play(5000.0, 4.0);
    CHECK(source.tempo() == 999.0);
    source.follower.prepare(rate);
    CHECK_FALSE(source.follower.tempo().has_value());
}
