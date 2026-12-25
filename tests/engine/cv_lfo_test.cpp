// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_lfo.hpp>
#include <evenflow/engine/lfo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::uint64_t seed = 5;
constexpr std::array<std::size_t, 1> blocks{256};

std::unique_ptr<CvGraph> graph_of(const Lfo& lfo, double level = 1.0, double bias = 0.0,
                                  CvRange range = cv_bipolar,
                                  std::vector<std::int64_t> resets = {})
{
    Built built;
    built.add<CvLfo>(CvLfo::settings_of(lfo, level, bias), seed, range,
                     lfo.rate_hz > Lfo::max_rate_hz);
    built.add<Gates>({}, std::move(resets), 10);
    built.join(1, 0);
    built.patch.cables.back().input = CvLfo::reset;
    return built.graph(256);
}

// The waveform, at a phase worked out for each frame by itself.
std::vector<double> reference(const Lfo& lfo, std::size_t frames, double cycles_per_frame)
{
    std::vector<double> all(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        const double at = static_cast<double>(n) * cycles_per_frame + lfo.phase_degrees / 360.0
                          + 2.0e-9;
        const double cycle = std::floor(at);
        all[n] = 5.0 * lfo_output(lfo, at - cycle, static_cast<std::uint64_t>(cycle), seed);
    }
    return all;
}

double furthest_apart(const std::vector<double>& a, const std::vector<double>& b)
{
    double most = 0.0;
    for (std::size_t n = 0; n < a.size(); ++n) {
        most = std::max(most, std::abs(a[n] - b[n]));
    }
    return most;
}

double largest_step(const std::vector<double>& all, double before)
{
    double most = 0.0;
    for (const double value : all) {
        most = std::max(most, std::abs(value - before));
        before = value;
    }
    return most;
}

} // namespace

TEST_CASE("An LFO's waveform is right on every frame, its edges included",
          "[engine][cv][LFO-2][LFO-4][LFO-5][LFO-7]")
{
    const LfoWaveform waveform =
        GENERATE(LfoWaveform::sine, LfoWaveform::triangle, LfoWaveform::ramp_up,
                 LfoWaveform::ramp_down, LfoWaveform::square, LfoWaveform::random);
    const double rate = GENERATE(0.7, 7.3, 39.7);
    Lfo lfo{.waveform = waveform, .rate_hz = rate};
    SECTION("as it is") {}
    SECTION("skewed") { lfo.shape = 0.6; }
    SECTION("skewed all the way") { lfo.shape = -1.0; }
    SECTION("in steps") { lfo.steps = 5; }
    SECTION("from another phase") { lfo.phase_degrees = 100.0; }
    SECTION("with jitter") { lfo.jitter = 0.3; }
    SECTION("in steps, with jitter")
    {
        lfo.steps = 3;
        lfo.jitter = 0.5;
    }
    const std::vector<double> out = heard(*graph_of(lfo), 0, 48000, blocks);
    INFO("waveform " << static_cast<int>(waveform) << " at " << rate);
    // Within 0.3 % of the way, which is what a straight line leaves of the steepest curve.
    CHECK(furthest_apart(out, reference(lfo, out.size(), rate / 48000.0)) < 0.03);
}

TEST_CASE("An LFO faster than 40 Hz is exact on every frame", "[engine][cv][LFO-3][TOOL-38]")
{
    const Lfo lfo{.waveform = LfoWaveform::sine, .rate_hz = 397.0, .times_ten = true};
    const std::vector<double> out = heard(*graph_of(lfo), 0, 9600, blocks);
    CHECK(furthest_apart(out, reference(lfo, out.size(), 397.0 / 48000.0)) < 1e-6);
}

TEST_CASE("Level and Bias work within the range that an LFO has",
          "[engine][cv][LFO-6][MOD-20][TOOL-43]")
{
    const Lfo lfo{.waveform = LfoWaveform::square, .rate_hz = 10.0};
    const auto ends = [&](double level, double bias, CvRange range) {
        const std::vector<double> out = heard(*graph_of(lfo, level, bias, range), 0, 4800, blocks);
        return std::pair{*std::ranges::min_element(out), *std::ranges::max_element(out)};
    };
    const auto check = [&](std::pair<double, double> got, double low, double high) {
        CHECK_THAT(got.first, WithinAbs(low, 1e-9));
        CHECK_THAT(got.second, WithinAbs(high, 1e-9));
    };
    check(ends(1.0, 0.0, cv_bipolar), -5.0, 5.0);
    check(ends(0.5, 0.0, cv_bipolar), -2.5, 2.5);
    check(ends(0.5, 0.5, cv_bipolar), 0.0, 5.0);
    check(ends(1.0, 0.5, cv_bipolar), -2.5, 5.0);
    check(ends(1.0, 0.0, {.low = -10.0, .high = 10.0}), -10.0, 10.0);
}

TEST_CASE("A synced LFO is where the song is", "[engine][cv][LFO-3][LFO-7]")
{
    Lfo lfo{.waveform = LfoWaveform::ramp_up, .synced = true};
    lfo.cycle = {.bars = 0, .note = 8};
    const double cycles = 3.5 / static_cast<double>(lfo.cycle.ticks(1));
    const auto graph = graph_of(lfo);
    const std::vector<double> out = heard(*graph, 0, 48000, blocks, 0, {.playing = true});
    CHECK(furthest_apart(out, reference(lfo, out.size(), cycles)) < 0.02);

    SECTION("stopped, it stands still")
    {
        const std::vector<double> still = heard(*graph, 0, 4800, blocks, 48000, {.frame = 48000});
        CHECK(largest_step(still, still.front()) == 0.0);
    }
    SECTION("moved while it is stopped, it goes there without a click")
    {
        double before = heard(*graph, 0, 256, blocks, 48000, {.frame = 48000}).back();
        const std::vector<double> after = heard(*graph, 0, 4800, blocks, 50000, {.frame = 50000});
        CHECK(largest_step(after, before) < 0.1);
        CHECK_THAT(after.back(), WithinAbs(reference(lfo, 50001, cycles).back(), 0.01));
    }
}

TEST_CASE("Smooth lets an LFO go no faster than it says", "[engine][cv][LFO-5]")
{
    Lfo lfo{.waveform = LfoWaveform::square, .rate_hz = 10.0};
    lfo.smooth = 0.5;
    const std::vector<double> out = heard(*graph_of(lfo), 0, 9600, blocks);
    // All the way of 10 V in a quarter of the 4800 frames.
    CHECK(largest_step(out, out.front()) < 10.0 / 1200.0 * 1.001);
    CHECK_THAT(out[2400 + 600], WithinAbs(0.0, 0.02));
    CHECK_THAT(out[2400 + 1300], WithinAbs(-5.0, 1e-9));
    CHECK_THAT(out[4800 + 600], WithinAbs(0.0, 0.02));

    // What is slower than that is as it was.
    Lfo slow{.waveform = LfoWaveform::triangle, .rate_hz = 10.0};
    const std::vector<double> plain = heard(*graph_of(slow), 0, 9600, blocks);
    slow.smooth = 0.9;
    CHECK(furthest_apart(heard(*graph_of(slow), 0, 9600, blocks), plain) < 0.02);
}

TEST_CASE("A free LFO starts again on the frame of a gate, and a synced one does not",
          "[engine][cv][LFO-8][TOOL-47]")
{
    Lfo lfo{.waveform = LfoWaveform::ramp_up, .rate_hz = 1.0};
    const std::vector<double> once = heard(*graph_of(lfo), 0, 3000, blocks);
    const std::vector<double> out =
        heard(*graph_of(lfo, 1.0, 0.0, cv_bipolar, {1001}), 0, 4001, blocks);
    CHECK(furthest_apart({out.begin(), out.begin() + 1001}, once) < 1e-9);
    CHECK(furthest_apart({out.begin() + 1001, out.end()}, once) < 1e-9);

    lfo.synced = true;
    CHECK(furthest_apart(heard(*graph_of(lfo, 1.0, 0.0, cv_bipolar, {1001}), 0, 4001, blocks, 0,
                               {.playing = true}),
                         heard(*graph_of(lfo), 0, 4001, blocks, 0, {.playing = true}))
          < 1e-9);
}

TEST_CASE("Hold keeps an LFO where it is, and it goes on from there", "[engine][cv][LFO-9]")
{
    const Lfo lfo{.waveform = LfoWaveform::ramp_up, .rate_hz = 1.0};
    const auto graph = graph_of(lfo);
    const double at = heard(*graph, 0, 1000, blocks).back();
    graph->set(0, CvLfo::hold, 1.0);
    const std::vector<double> held = heard(*graph, 0, 5000, blocks);
    CHECK(largest_step(held, held.front()) == 0.0);
    CHECK_THAT(held.back(), WithinAbs(at, 0.001));
    graph->set(0, CvLfo::hold, 0.0);
    const std::vector<double> after = heard(*graph, 0, 1000, blocks);
    CHECK(largest_step(after, held.back()) < 0.001);
    CHECK_THAT(after.back(), WithinAbs(reference(lfo, 2000, 1.0 / 48000.0).back(), 0.001));
}

TEST_CASE("An LFO held from the start stays where its cycle starts", "[engine][cv][LFO-9]")
{
    Lfo lfo{.waveform = LfoWaveform::ramp_up, .rate_hz = 1.0};
    lfo.hold = true;
    CHECK_THAT(heard(*graph_of(lfo), 0, 5000, blocks).back(), WithinAbs(-5.0, 1e-6));
}

TEST_CASE("An LFO's settings change without a click", "[engine][cv][LFO-3][LFO-4][LFO-5]")
{
    const Lfo lfo{.waveform = LfoWaveform::sine, .rate_hz = 1.0};
    const auto graph = graph_of(lfo);
    const double before = heard(*graph, 0, 14000, blocks).back();
    const std::size_t input =
        GENERATE(as<std::size_t>{}, CvLfo::waveform, CvLfo::steps, CvLfo::synced, CvLfo::phase,
                 CvLfo::shape, CvLfo::rate, CvLfo::smooth, CvLfo::level, CvLfo::bias);
    graph->set(0, input, input == CvLfo::waveform ? 0.4 : input == CvLfo::steps ? 0.3 : 0.9);
    INFO("input " << input);
    // It takes 5 ms, in which another phase goes through nearly a whole sine: 0.12 V a frame.
    CHECK(largest_step(heard(*graph, 0, 200, blocks), before) < 0.13);
}

TEST_CASE("An LFO is the same in blocks of any size", "[engine][cv][TOOL-39]")
{
    Lfo lfo{.waveform = GENERATE(LfoWaveform::triangle, LfoWaveform::square, LfoWaveform::random),
            .rate_hz = 23.0};
    lfo.jitter = GENERATE(0.0, 0.2);
    lfo.smooth = GENERATE(0.0, 0.3);
    constexpr std::array<std::size_t, 4> other{17, 1, 200, 64};
    const std::vector<std::int64_t> resets{777, 5001};
    CHECK(heard(*graph_of(lfo, 1.0, 0.0, cv_bipolar, resets), 0, 20000, blocks)
          == heard(*graph_of(lfo, 1.0, 0.0, cv_bipolar, resets), 0, 20000, other));
}

TEST_CASE("An LFO goes on through an edit", "[engine][cv][RT-2]")
{
    const Lfo lfo{.waveform = LfoWaveform::sine, .rate_hz = 3.0};
    const std::vector<double> whole = heard(*graph_of(lfo), 0, 6000, blocks);
    const auto graph = graph_of(lfo);
    (void)heard(*graph, 0, 2500, blocks);
    const auto next = graph_of(lfo);
    next->take_over_from(*graph);
    CHECK(furthest_apart(heard(*next, 0, 3500, blocks, 2500),
                         {whole.begin() + 2500, whole.end()})
          < 0.005);
}

TEST_CASE("An LFO says while it rises, while it falls, and when a cycle ends",
          "[engine][cv][TOOL-66]")
{
    // A triangle from 0: up in 1200 frames, down in 2400 and up again.
    Lfo lfo{.waveform = LfoWaveform::triangle, .rate_hz = 10.0};
    const auto gate = [&](std::size_t output) {
        return heard(*graph_of(lfo), 0, 4800 * 4, blocks, 0, {}, output);
    };
    const std::vector<double> out = gate(SlopeOutput::value);
    const std::vector<double> rise = gate(SlopeOutput::rise);
    const std::vector<double> fall = gate(SlopeOutput::fall);
    for (std::size_t n = 0; n + 1 < out.size(); ++n) {
        INFO(n);
        REQUIRE((rise[n] == cv_gate_volts) == (out[n + 1] > out[n]));
        REQUIRE((fall[n] == cv_gate_volts) == (out[n + 1] < out[n]));
    }
    const std::vector<double> end = gate(SlopeOutput::end);
    CHECK(ups(end) == std::vector<std::size_t>{4800, 9600, 14400});
    CHECK(end[4800 + 239] == cv_gate_volts); // for 5 ms
    CHECK(end[4800 + 240] == 0.0);
    // One too fast for that has gates apart all the same.
    lfo.rate_hz = 400.0;
    CHECK(ups(gate(SlopeOutput::end)).size() == 159);
}

TEST_CASE("The cycles of a synced LFO end where the song says", "[engine][cv][TOOL-66]")
{
    const Lfo lfo{.synced = true, .cycle = {.bars = 0, .note = 4}};
    const Song song{.playing = true};
    const auto cycle = static_cast<std::size_t>(
        std::llround(static_cast<double>(LfoCycle{.bars = 0, .note = 4}.ticks(4 * ticks_per_quarter_note))
                     / song.ticks_per_frame));
    const std::vector<std::size_t> ends =
        ups(heard(*graph_of(lfo), 0, 4 * cycle + 100, blocks, 0, song, SlopeOutput::end));
    REQUIRE(ends.size() == 4);
    for (std::size_t n = 0; n < 4; ++n) {
        CHECK_THAT(static_cast<double>(ends[n]),
                   WithinAbs(static_cast<double>((n + 1) * cycle), 3.0));
    }
    // Stopped, it stands still, and nothing goes on.
    const Song stopped{.playing = false};
    for (const std::size_t output : {SlopeOutput::rise, SlopeOutput::fall, SlopeOutput::end}) {
        CHECK(std::ranges::max(heard(*graph_of(lfo), 0, 5000, blocks, 0, stopped, output)) == 0.0);
    }
}
