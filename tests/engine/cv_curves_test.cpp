// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_control.hpp>
#include <evenflow/engine/cv_curves.hpp>
#include <evenflow/engine/lfo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::array<std::size_t, 1> blocks{256};

// At 3.5 ticks a frame: a point on frame 1000, one between 2000 and 2001, a step on 3000.
const AutomationPoints points{{.tick = 0, .value = 0.0},
                              {.tick = 3500, .value = 1.0, .curve = 0.4},
                              {.tick = 7001, .value = 0.25, .hold = true},
                              {.tick = 10500, .value = 0.75}};

double right(double frame, bool stepped)
{
    const double tick = frame * 3.5;
    if (tick < 3500.0) {
        return tick / 3500.0;
    }
    if (tick < 7001.0) {
        return 1.0 - 0.75 * bent((tick - 3500.0) / 3501.0, 0.4);
    }
    return tick < 10500.0 && stepped ? 0.25 : 0.75;
}

std::unique_ptr<CvGraph> graph_of(const AutomationPoints& all, bool smoothed)
{
    Built built;
    built.add<CvLane>({}, all, DestinationRange{.smoothed = smoothed});
    return built.graph(256);
}

} // namespace

TEST_CASE("A Lane is on its curve in every frame, with its steps on theirs",
          "[engine][cv][AUT-3][AUT-5][TOOL-39]")
{
    const bool smoothed = GENERATE(false, true);
    const std::vector<double> out =
        heard(*graph_of(points, smoothed), 0, 4000, blocks, 0, {.playing = true});
    for (std::size_t n = 0; n < out.size(); ++n) {
        if (smoothed && n >= 3000 && n < 3240) {
            continue;
        }
        INFO("frame " << n);
        REQUIRE_THAT(out[n], WithinAbs(right(static_cast<double>(n), true), 1e-3));
    }
    if (smoothed) { // over 5 ms
        CHECK_THAT(out[3000], WithinAbs(0.25, 0.003));
        CHECK_THAT(out[3120], WithinAbs(0.5, 1e-6));
    }
    constexpr std::array<std::size_t, 4> other{17, 1, 200, 64};
    const std::vector<double> cut =
        heard(*graph_of(points, smoothed), 0, 4000, other, 0, {.playing = true});
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE_THAT(cut[n], WithinAbs(out[n], 1e-9));
    }
}

TEST_CASE("A Lane goes on from another place in the song without a click, and stands still "
          "with it",
          "[engine][cv][AUT-5]")
{
    const auto graph = graph_of(points, true);
    const double before = heard(*graph, 0, 512, blocks, 0, {.playing = true}).back();
    const std::vector<double> out =
        heard(*graph, 0, 512, blocks, 3500, {.playing = true, .frame = 3500});
    CHECK_THAT(out.front(), WithinAbs(before, 0.003));
    CHECK_THAT(out[240], WithinAbs(0.75, 1e-9));
    const std::vector<double> still = heard(*graph, 0, 512, blocks, 500, {.frame = 500});
    CHECK_THAT(still[240], WithinAbs(0.5, 1e-6));
    CHECK(still[240] == still[511]);
}

TEST_CASE("A Lane says from which frame on it counts", "[engine][cv][AUT-9]")
{
    Built built;
    CvLane& lane = built.add<CvLane>({}, points, DestinationRange{});
    const auto graph = built.graph(256);
    std::array<double, 256> on{};
    graph->run(256, 0);
    lane.set_counts(false, 356);
    graph->run(256, 0);
    graph->read(0, CvAutomation::on, on);
    CHECK(on[99] == 10.0);
    CHECK(on[100] == 0.0);
    std::array<std::size_t, 4> jumps{};
    REQUIRE(graph->jumps(0, CvAutomation::on, jumps) == 1);
    CHECK(jumps[0] == 100);
    CHECK(graph->at(0, CvAutomation::on, 99) == 10.0);
    CHECK(graph->at(0, CvAutomation::on, 100) == 0.0);
}

TEST_CASE("Clip Automation counts while its clip plays, and lets go where it was",
          "[engine][cv][CLA-1][CLA-4]")
{
    const std::vector<CurveOfClip> clips{
        {.points = std::make_shared<const AutomationPoints>(
             AutomationPoints{{.tick = 0, .value = 0.0}, {.tick = 1000, .value = 1.0}}),
         .clip = ClipId{1}}};
    Built built;
    CvControl& control = built.add<CvControl>(CvControl::settings_of(0.9),
                                              CvControl::Kind::smooth);
    CvClipAutomation& automation = built.add<CvClipAutomation>({}, clips, DestinationRange{});
    for (const auto& [from, to] : {std::pair{CvAutomation::travel, CvControl::clips},
                                  std::pair{CvAutomation::on, CvControl::clips_on}}) {
        built.join(1, 0);
        built.patch.cables.back().output = from;
        built.patch.cables.back().input = to;
    }
    const auto graph = built.graph(1024);
    const std::vector<ClipPart> parts{
        {.frames = 100}, {.frames = 500, .clip = ClipId{1}, .starts = true, .per_frame = 1.0},
        {.frames = 424}};
    automation.play(parts, graph->now());
    graph->run(1024, 0);
    std::array<double, 1024> out{};
    graph->read(0, 0, out);
    CHECK_THAT(out[99], WithinAbs(0.9, 1e-9));
    CHECK_THAT(out[100], WithinAbs(0.9, 0.005));
    CHECK_THAT(out[400], WithinAbs(0.3, 1e-4));
    CHECK_THAT(out[599], WithinAbs(0.499, 1e-3));
    // Back to the control in 5 ms, from where it was.
    CHECK_THAT(out[720], WithinAbs(0.7, 2e-3));
    CHECK_THAT(out[840], WithinAbs(0.9, 1e-9));
    CHECK_FALSE(control.held());
}
