// SPDX-License-Identifier: AGPL-3.0-or-later

// Segments: one curve that is an envelope, an LFO or a step sequencer by its settings alone.

#include "cv_patches.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/segments.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <stdexcept>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;
using Segment = Segments::Segment;

namespace {

constexpr double ms = 0.001; // 48 frames

Segments of(std::vector<Segment> segments)
{
    for (std::size_t n = 0; n < segments.size(); ++n) {
        segments[n].id = static_cast<int>(n) + 1;
    }
    Segments tool;
    tool.segments = std::move(segments);
    return tool;
}

// Attack, decay, sustain and release, which begins as the gate goes off, wherever it is.
Segments envelope()
{
    Segments tool = of({{.level = 10.0, .time_s = 10 * ms},
                        {.level = 4.0, .time_s = 5 * ms},
                        {.kind = SegmentKind::wait, .level = 4.0, .until_off = true},
                        {.level = 0.0, .time_s = 20 * ms}});
    tool.loop = true;
    tool.loop_first = tool.loop_last = 3;
    return tool;
}

// Runs it with gates at those frames into its first input, or with nothing there.
struct Run {
    Run(const Segments& tool, std::vector<std::int64_t> gates, std::int64_t length)
    {
        if (!gates.empty()) {
            built.add<Gates>({}, std::move(gates), length);
        }
        of = built.patch.modules.size();
        built.add_tool(tool);
        if (of > 0) {
            built.join(0, of);
        }
        graph = built.graph(1000);
    }
    std::vector<double> frames(std::size_t output, std::size_t count,
                               std::span<const std::size_t> blocks = mixed)
    {
        std::vector<double> all(count);
        std::size_t at = 0;
        for (std::size_t n = 0; at < count; ++n) {
            const std::size_t block = std::min(blocks[n % blocks.size()], count - at);
            graph->run(block, static_cast<std::int64_t>(at));
            graph->read(of, output, std::span{all}.subspan(at, block));
            at += block;
        }
        return all;
    }

    static constexpr std::array<std::size_t, 3> mixed{64, 1, 100};
    static constexpr std::array<std::size_t, 1> large{1000};
    Built built;
    std::unique_ptr<CvGraph> graph;
    std::size_t of = 0;
};

double line(double from, double to, double at, double over)
{
    return from + (to - from) * std::clamp(at / over, 0.0, 1.0);
}

} // namespace

TEST_CASE("Segments are an envelope", "[engine][cv][TOOL-26][TOOL-27][TOOL-28]")
{
    Run run(envelope(), {101, 3000}, 1500);
    const std::vector<double> out = run.frames(Segments::curve, 5000);
    CHECK(Run(envelope(), {101, 3000}, 1500).frames(Segments::curve, 5000, Run::large) == out);
    const auto expected = [](double at) { // from the gate, which is on for 1,500 frames
        return at < 0.0      ? 0.0
               : at < 480.0  ? line(0.0, 10.0, at, 480.0)
               : at < 1500.0 ? line(10.0, 4.0, at - 480.0, 240.0)
                             : line(4.0, 0.0, at - 1500.0, 960.0);
    };
    for (std::size_t n = 0; n < out.size(); ++n) {
        const auto at = static_cast<double>(n);
        INFO(n);
        REQUIRE_THAT(out[n], WithinAbs(n < 3000 ? expected(at - 101.0) : expected(at - 3000.0),
                                       1e-6));
    }
}

TEST_CASE("Started again it goes on from its value, or from zero, and a short gate lets go early",
          "[engine][cv][TOOL-28][TOOL-31]")
{
    // The second gate comes in the release of the first.
    Segments tool = envelope();
    const auto out = Run(tool, {0, 1000}, 240).frames(Segments::curve, 3000);
    CHECK_THAT(out[240], WithinAbs(5.0, 1e-6)); // half of the attack
    CHECK_THAT(out[240 + 480], WithinAbs(2.5, 1e-6));
    const double there = 5.0 * (1.0 - 760.0 / 960.0);
    CHECK_THAT(out[1000], WithinAbs(there, 1e-6));
    CHECK_THAT(out[1240], WithinAbs(there + 0.5 * (10.0 - there), 1e-6));
    for (std::size_t n = 1; n < out.size(); ++n) {
        REQUIRE(std::abs(out[n] - out[n - 1]) < 0.03);
    }
    tool.from_zero = true;
    const auto zero = Run(tool, {0, 1000}, 240).frames(Segments::curve, 3000);
    CHECK_THAT(zero[1000], WithinAbs(0.0, 1e-9));
    CHECK_THAT(zero[1240], WithinAbs(5.0, 1e-6));
}

TEST_CASE("Segments with a loop over all and no gate are an LFO", "[engine][cv][TOOL-28]")
{
    // 100.4 and 200.2 frames: no part of a frame is lost as it goes round.
    Segments tool = of({{.level = 5.0, .time_s = 100.4 / 48'000.0},
                        {.level = -5.0, .time_s = 200.2 / 48'000.0}});
    tool.loop = true;
    tool.loop_last = 2;
    const std::vector<double> out = Run(tool, {}, 0).frames(Segments::curve, 60'000);
    for (std::size_t n = 400; n < out.size(); ++n) {
        const double at = std::fmod(static_cast<double>(n), 300.6);
        const double expected = at < 100.4 ? line(-5.0, 5.0, at, 100.4)
                                           : line(5.0, -5.0, at - 100.4, 200.2);
        INFO(n);
        REQUIRE_THAT(out[n], WithinAbs(expected, 0.11)); // a frame at the steepest
    }

    // With a gate it goes round while that is held, and for ever if so set.
    const auto last = [&tool](std::size_t frame) {
        const auto held = Run(tool, {0}, 900).frames(Segments::curve, 5000);
        return held[frame];
    };
    CHECK(last(4999) == last(1000));
    tool.for_ever = true;
    CHECK(last(4999) != last(1000));
}

TEST_CASE("Moved on by gates Segments are a step sequencer, of which a step can be a ramp",
          "[engine][cv][TOOL-29]")
{
    Segments tool = of({{.kind = SegmentKind::hold, .level = 1.0},
                        {.level = 2.0, .time_s = 5 * ms},
                        {.kind = SegmentKind::hold, .level = 3.0, .glide_s = 2 * ms},
                        {.kind = SegmentKind::wait, .level = 4.0}});
    tool.by_steps = true;
    std::vector<std::int64_t> gates;
    for (std::int64_t n = 0; n < 12; ++n) {
        gates.push_back(5 + 1000 * n);
    }
    const auto levels = [&] {
        const auto out = Run(tool, gates, 100).frames(Segments::curve, 12'001);
        std::vector<int> all;
        for (std::size_t n = 0; n < 12; ++n) {
            const double value = out[(n + 1) * 1000];
            all.push_back(static_cast<int>(std::lround(value)));
            CHECK_THAT(value, WithinAbs(all.back(), 1e-9));
        }
        return all;
    };
    CHECK(levels() == std::vector<int>{1, 2, 3, 4, 1, 2, 3, 4, 1, 2, 3, 4});
    const auto out = Run(tool, gates, 100).frames(Segments::curve, 4000);
    CHECK(out[4] == 0.0);
    CHECK(out[5] == 1.0);
    CHECK_THAT(out[1005 + 120], WithinAbs(1.5, 1e-6));
    CHECK_THAT(out[2005 + 48], WithinAbs(2.5, 1e-6));
    CHECK(out[3005] == 4.0);

    tool.direction = StepDirection::backward;
    CHECK(levels() == std::vector<int>{4, 3, 2, 1, 4, 3, 2, 1, 4, 3, 2, 1});
    tool.direction = StepDirection::there_and_back;
    CHECK(levels() == std::vector<int>{1, 2, 3, 4, 3, 2, 1, 2, 3, 4, 3, 2});
    tool.loop = true;
    tool.loop_first = 2;
    tool.loop_last = 3;
    tool.direction = StepDirection::forward;
    CHECK(levels() == std::vector<int>{2, 3, 2, 3, 2, 3, 2, 3, 2, 3, 2, 3});
    tool.loop = false;
    tool.direction = StepDirection::random_order;
    const std::vector<int> random = levels();
    CHECK(levels() == random);
    CHECK(std::set<int>(random.begin(), random.end()).size() >= 3);
    tool.sequence = 1;
    CHECK(levels() != random);
}

TEST_CASE("Each kind of segment gets to its level in its way, and lets CV through",
          "[engine][cv][TOOL-27]")
{
    SECTION("a bent ramp, a hold that glides, and a wait for the next gate")
    {
        const Segments tool = of({{.level = 8.0, .time_s = 10 * ms, .bend = 0.5},
                                  {.kind = SegmentKind::hold, .level = 2.0, .time_s = 10 * ms,
                                   .glide_s = 5 * ms},
                                  {.kind = SegmentKind::wait, .level = 6.0},
                                  {.kind = SegmentKind::hold, .level = -3.0, .time_s = 1 * ms}});
        const auto out = Run(tool, {0, 3000}, 10).frames(Segments::curve, 4000);
        CHECK_THAT(out[240], WithinAbs(8.0 * bent(0.5, 0.5), 0.02));
        CHECK_THAT(out[480], WithinAbs(8.0, 1e-6));
        CHECK_THAT(out[600], WithinAbs(5.0, 1e-6));
        CHECK_THAT(out[800], WithinAbs(2.0, 1e-6));
        CHECK(out[959] == 2.0);
        CHECK(out[960] == 6.0);
        CHECK(out[2999] == 6.0);
        CHECK(out[3000] == -3.0);
        CHECK(out[3999] == -3.0); // it stays there
    }
    SECTION("a synced one goes by the tempo")
    {
        Built built;
        built.add_tool(of({{.level = 10.0, .synced = true, .length = {.bars = 0, .note = 4}}}));
        const auto graph = built.graph(30'000);
        graph->run(30'000, 0,
                   {.seconds_per_frame = 1.0 / 48'000.0,
                    .ticks_per_frame = static_cast<double>(ticks_per_quarter_note) / 24'000.0});
        CHECK_THAT(graph->at(0, 0, 12'000), WithinAbs(5.0, 0.01));
        CHECK_THAT(graph->at(0, 0, 24'001), WithinAbs(10.0, 1e-6));
    }
    SECTION("what is patched to a level goes through while the segment runs")
    {
        Built built;
        built.add<Saw>({}, 100'000, 0.001);
        built.add_tool(of({{.kind = SegmentKind::hold, .time_s = 10 * ms},
                           {.kind = SegmentKind::hold, .level = 1.0, .time_s = 10 * ms},
                           {.kind = SegmentKind::wait}}));
        for (const std::size_t place : {0U, 2U}) {
            built.join(0, 1);
            built.patch.cables.back().input = Segments::segment + 0U + place * Segment::count
                                              + 1U; // its level
        }
        const auto graph = built.graph(1000);
        graph->run(1000, 0);
        graph->run(1000, 1000);
        std::vector<double> out(1000);
        graph->read(1, 0, out);
        CHECK_THAT(out[500], WithinAbs(1.5, 1e-6));
        CHECK_THAT(out[999], WithinAbs(1.999, 1e-6));
    }
}

TEST_CASE("Each segment has a gate, and the end of the last a short one",
          "[engine][cv][TOOL-30][TOOL-4]")
{
    const Segments tool = of({{.time_s = 10 * ms}, {.time_s = 5 * ms}});
    CHECK(tool.output_count() == 6);
    CHECK(tool.output_name(Segments::curve) == "Curve");
    CHECK(tool.output_name(Segments::rise) == "Rise");
    CHECK(tool.output_name(Segments::fall) == "Fall");
    CHECK(tool.output_name(Segments::end) == "EOC");
    CHECK(tool.output_name(Segments::gate + 1) == "Gate 2");
    const auto on = [&](std::size_t output, std::size_t from, std::size_t to) {
        const auto out = Run(tool, {7}, 100).frames(output, 2000);
        for (std::size_t n = 0; n < out.size(); ++n) {
            INFO(output << ' ' << n);
            REQUIRE(out[n] == (n >= from && n < to ? cv_gate_volts : 0.0));
        }
    };
    on(Segments::gate, 7, 487);
    on(Segments::gate + 1, 487, 727);
    on(Segments::end, 727, 967);
}

TEST_CASE("Segments say while they rise and fall, and when a round of all of them ends",
          "[engine][cv][TOOL-66]")
{
    // Up in 480 frames, 480 at the top, down in 480.
    Segments tool = of({{.level = 5.0, .time_s = 10 * ms},
                        {.kind = SegmentKind::hold, .level = 5.0, .time_s = 10 * ms},
                        {.level = 0.0, .time_s = 10 * ms}});
    const auto is = [&](std::size_t output, std::size_t frame) {
        return Run(tool, {0}, 100).frames(output, 2000)[frame] == cv_gate_volts;
    };
    CHECK(is(Segments::rise, 0));
    CHECK(is(Segments::rise, 479));
    CHECK_FALSE(is(Segments::rise, 480));
    CHECK_FALSE(is(Segments::fall, 700)); // it stands still
    CHECK(is(Segments::fall, 960));
    CHECK(is(Segments::fall, 1439));
    CHECK_FALSE(is(Segments::fall, 1440));
    tool.loop = true;
    tool.loop_last = 3;
    CHECK(ups(Run(tool, {}, 0).frames(Segments::end, 5000))
          == std::vector<std::size_t>{1440, 2880, 4320});
    // Round some of them, it is not a cycle.
    tool.loop_last = 2;
    CHECK(ups(Run(tool, {}, 0).frames(Segments::end, 5000)).empty());
}

TEST_CASE("Segments that take no time do not stop it", "[engine][cv][TOOL-27]")
{
    Segments tool = of({{.level = 5.0, .time_s = 0.0}, {.level = -5.0, .time_s = 0.0}});
    tool.loop = true;
    tool.loop_last = 2;
    const auto out = Run(tool, {}, 0).frames(Segments::curve, 1000);
    CHECK(std::ranges::all_of(out, [](double value) { return std::abs(value) <= 5.0; }));
}

TEST_CASE("Segments are added, moved and removed while it runs, without a jump",
          "[engine][cv][TOOL-26][RT-2]")
{
    Segments tool = of({{.level = 10.0, .time_s = 0.05}, {.level = 0.0, .time_s = 0.05}});
    tool.loop = true;
    tool.loop_last = 2;
    Built first;
    first.add_tool(tool);
    std::unique_ptr<CvGraph> graph = first.graph(1000);
    std::vector<double> all;
    std::int64_t at = 0;
    const auto play = [&](std::size_t blocks) {
        for (std::size_t n = 0; n < blocks; ++n) {
            graph->run(100, at);
            at += 100;
            all.resize(all.size() + 100);
            graph->read(0, 0, std::span{all}.last(100));
        }
    };
    const auto change = [&] {
        Built built;
        built.add_tool(tool);
        std::unique_ptr<CvGraph> next = built.graph(1000);
        next->take_over_from(*graph);
        graph = std::move(next);
    };
    play(13);
    // Before the one that runs, which goes on.
    REQUIRE(tool.insert(0, {.level = -4.0, .time_s = 0.02}));
    CHECK(tool.loop_first == 2); // round the same two
    CHECK(tool.loop_last == 3);
    change();
    play(1);
    CHECK_THAT(all.back(), WithinAbs(10.0 * 1399.0 / 2400.0, 1e-6));
    play(40);
    tool.move(2, 0);
    change();
    play(31);
    while (tool.segments.size() > 1) { // the one that runs among them
        REQUIRE(tool.remove(0));
        change();
        play(7);
    }
    CHECK_FALSE(tool.remove(0));
    for (std::size_t n = 1; n < all.size(); ++n) {
        INFO(n);
        REQUIRE(std::abs(all[n] - all[n - 1]) < 0.05);
    }

    while (tool.segments.size() < Segments::max_segments) {
        REQUIRE(tool.insert(tool.segments.size(), {}));
    }
    CHECK_FALSE(tool.insert(0, {}));
    check_settings(tool);
}

TEST_CASE("What is patched to a segment moves with it, and goes when it goes",
          "[engine][TOOL-26][TOOL-4][MOD-19]")
{
    const TempFolder folder;
    Project project(folder.path());
    const ModulatorId lfo = project.add_lfo();
    const ModulatorId id = project.add_module(of({{}, {.level = 2.0}, {}}));
    const auto level_of = [](std::size_t place) { return Segments::segment + 0U + place * 8U + 1U; };
    REQUIRE(Segment::count == 8);
    const auto into = [&](std::size_t place) {
        return project.add_offset(ModuleOutput(lfo, 0),
                                  ModulatorSettingDestination{id, level_of(place)}, 0.5);
    };
    const AmountId second = into(1);
    const AmountId third = into(2);
    const AmountId out = project.add_offset(
        ModuleOutput(id, Segments::gate + 1),
        ModulatorSettingDestination{lfo, LfoSetting::gate}, 1.0);
    const auto found = [&project](AmountId amount) {
        const auto& all = project.amounts();
        const auto at = std::ranges::find(all, amount, &ModulationAmount::id);
        return at != all.end() ? std::optional(*at) : std::nullopt;
    };
    const auto change = [&](const auto& edit) {
        Modulator changed = project.modulator(id);
        edit(std::get<Segments>(changed.kind));
        project.set_modulator(changed);
    };

    change([](Segments& tool) { tool.insert(1, {}); });
    CHECK(std::get<ModulatorSettingDestination>(found(second)->destination).setting
          == level_of(2));
    CHECK(std::get<ModulatorSettingDestination>(found(third)->destination).setting
          == level_of(3));
    CHECK(std::get<ModuleOutput>(found(out)->source).output == Segments::gate + 2);

    change([](Segments& tool) { tool.move(3, 0); });
    CHECK(std::get<ModulatorSettingDestination>(found(third)->destination).setting
          == level_of(0));
    CHECK(std::get<ModulatorSettingDestination>(found(second)->destination).setting
          == level_of(3));

    change([](Segments& tool) { tool.remove(3); });
    CHECK_FALSE(found(second));
    CHECK_FALSE(found(out));
    CHECK(found(third));
}

TEST_CASE("Segments are saved and opened, and a new one is of use at once",
          "[engine][TOOL-26][TOOL-27][PRJ-3]")
{
    const TempFolder folder;
    Project project(folder.path());
    CHECK(Segments{}.segments.size() == 3);
    const Segments usual = Segments::usual();
    CHECK(usual.segments.size() == 3);
    const ModulatorId id = project.add_module(usual);
    const Project opened = read_project_document(project_document(project), folder.path());
    CHECK(opened.modulator(id) == project.modulator(id));
    const auto out = Run(usual, {0}, 24'000).frames(Segments::curve, 60'000);
    CHECK_THAT(out[4800], WithinAbs(10.0, 1e-6));
    CHECK_THAT(out[23'999], WithinAbs(5.0, 1e-6));
    CHECK_THAT(out[48'001], WithinAbs(0.0, 1e-6));

    Segments twice = usual;
    twice.segments[1].id = twice.segments[0].id;
    CHECK_THROWS_AS(project.add_module(twice), std::invalid_argument);
}
