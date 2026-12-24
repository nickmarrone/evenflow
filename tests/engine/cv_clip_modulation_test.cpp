// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_clip_modulation.hpp>
#include <evenflow/engine/lfo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::array<std::size_t, 1> blocks{256};
constexpr ClipId first{1};
constexpr ClipId second{2};

// At a tick a frame.
AutomationPlayer::OfClip curve(ClipId clip, AutomationPoints points,
                               std::optional<Tick> length = {})
{
    return {.points = std::make_shared<const AutomationPoints>(std::move(points)),
            .clip = clip,
            .length = length};
}

ClipPart part(std::size_t frames, ClipId clip, double place = 0.0)
{
    return {.frames = frames,
            .clip = clip,
            .starts = true,
            .place = place,
            .since = place,
            .per_frame = 1.0};
}

ClipPart looped(ClipPart part, double begin, double end)
{
    part.loops = true;
    part.loop_begin = begin;
    part.loop_end = end;
    return part;
}

struct Playing {
    std::unique_ptr<CvGraph> graph;
    CvClipModulation* module = nullptr;

    explicit Playing(const std::vector<AutomationPlayer::OfClip>& clips)
    {
        Built built;
        module = &built.add<CvClipModulation>(CvClipModulation::settings_of(), clips, cv_bipolar);
        graph = built.graph(256);
    }
    // Goes through the parts in blocks of those lengths.
    std::vector<double> plays(std::vector<ClipPart> parts,
                              std::span<const std::size_t> lengths = blocks)
    {
        std::vector<double> all;
        for (std::size_t n = 0; !parts.empty(); ++n) {
            std::vector<ClipPart> now;
            std::size_t block = 0;
            const std::size_t most = lengths[n % lengths.size()];
            while (block < most && !parts.empty()) {
                ClipPart& next = parts.front();
                ClipPart& taken = now.emplace_back(next);
                taken.frames = std::min(next.frames, most - block);
                block += taken.frames;
                next.frames -= taken.frames;
                next.starts = false;
                const double on = static_cast<double>(taken.frames) * next.per_frame;
                next.since += on;
                next.place += on;
                if (next.loops && next.place >= next.loop_end) {
                    next.place = next.loop_begin
                                 + std::fmod(next.place - next.loop_begin,
                                             next.loop_end - next.loop_begin);
                }
                if (next.frames == 0) {
                    parts.erase(parts.begin());
                }
            }
            module->play(now, graph->now());
            graph->run(block, graph->now());
            const std::size_t at = all.size();
            all.resize(at + block);
            graph->read(0, 0, std::span{all}.subspan(at, block));
        }
        return all;
    }
};

const AutomationPoints ramp{{.tick = 0, .value = 0.0},
                            {.tick = 1000, .value = 1.0},
                            {.tick = 1500, .value = -1.0, .hold = true},
                            {.tick = 2003, .value = 0.5}};

} // namespace

TEST_CASE("Clip Modulation puts out the curve of the clip that plays, and 0 without one",
          "[engine][cv][CLM-1][CLM-3]")
{
    Playing playing({curve(first, ramp)});
    const std::vector<double> out = playing.plays(
        {part(500, ClipId{}), part(3000, first), part(1000, second), part(500, ClipId{})});
    const auto at = [&](std::size_t frame, double volts) {
        INFO("frame " << frame);
        CHECK_THAT(out[frame], WithinAbs(volts, 1e-4));
    };
    at(499, 0.0);
    at(500 + 500, 2.5);
    at(500 + 1000, 5.0);
    at(500 + 1250, 0.0);
    at(500 + 1500, -5.0);
    // The step is on its frame.
    at(500 + 2002, -5.0);
    at(500 + 2003, 2.5);
    at(3499, 2.5);
    // To 0 in 5 ms.
    at(3500 + 120, 1.25);
    at(3500 + 240, 0.0);
    at(4999, 0.0);
}

TEST_CASE("The way between two points of a clip's curve bends", "[engine][cv][CLM-1]")
{
    Playing playing({curve(first, {{.tick = 0, .value = -1.0, .curve = 0.6},
                                   {.tick = 2000, .value = 1.0}})});
    const std::vector<double> out = playing.plays({part(2400, first)});
    for (std::size_t n = 240; n < 2000; ++n) {
        INFO(n);
        REQUIRE_THAT(out[n], WithinAbs(-5.0 + 10.0 * bent(static_cast<double>(n) / 2000.0, 0.6),
                                       0.01));
    }
}

TEST_CASE("A clip's curve goes round with its loop, or by a length of its own",
          "[engine][cv][CLM-1][CLA-2]")
{
    const AutomationPoints saw{{.tick = 0, .value = -1.0}, {.tick = 1000, .value = 1.0}};
    Playing with_loop({curve(first, saw)});
    const std::vector<double> out = with_loop.plays({looped(part(3000, first), 200.0, 701.0)});
    CHECK_THAT(out[700], WithinAbs(2.0, 1e-4));
    CHECK_THAT(out[701], WithinAbs(-3.0, 1e-4));
    CHECK_THAT(out[701 + 501], WithinAbs(-3.0, 1e-4));

    Playing own({curve(first, saw, 1000)});
    const std::vector<double> round = own.plays({looped(part(3000, first), 200.0, 701.0)});
    CHECK_THAT(round[999], WithinAbs(4.99, 1e-4));
    CHECK_THAT(round[1000], WithinAbs(-5.0, 1e-4));
    CHECK_THAT(round[2500], WithinAbs(0.0, 1e-4));
}

TEST_CASE("From one clip's curve to another it goes without a click", "[engine][cv][CLM-3]")
{
    Playing playing({curve(first, {{.tick = 0, .value = 1.0}}),
                     curve(second, {{.tick = 0, .value = -1.0}})});
    const std::vector<double> out = playing.plays({part(1003, first), part(1000, second)});
    CHECK_THAT(out[1002], WithinAbs(5.0, 1e-9));
    CHECK_THAT(out[1003], WithinAbs(5.0, 0.05));
    CHECK_THAT(out[1003 + 120], WithinAbs(0.0, 1e-6));
    CHECK_THAT(out[1003 + 240], WithinAbs(-5.0, 1e-6));
}

TEST_CASE("Clip Modulation is the same in blocks of any size, and goes on through an edit",
          "[engine][cv][TOOL-39][RT-2]")
{
    const std::vector<ClipPart> parts{part(503, first), looped(part(4000, first, 40.0), 30.0, 999.0),
                                      part(700, ClipId{}), part(900, second)};
    const std::vector<AutomationPlayer::OfClip> curves{
        curve(first, ramp), curve(second, {{.tick = 0, .value = 1.0, .curve = 1.0},
                                           {.tick = 333, .value = 0.0}})};
    const std::vector<double> whole = Playing(curves).plays(parts);
    constexpr std::array<std::size_t, 4> other{17, 1, 200, 64};
    const std::vector<double> cut = Playing(curves).plays(parts, other);
    REQUIRE(cut.size() == whole.size());
    for (std::size_t n = 0; n < cut.size(); ++n) {
        INFO(n);
        REQUIRE_THAT(cut[n], WithinAbs(whole[n], 1e-9));
    }

    Playing before(curves);
    const double last = before.plays({part(800, first)}).back();
    Playing after({curve(first, {{.tick = 0, .value = -1.0}})});
    after.graph->take_over_from(*before.graph);
    const std::vector<double> out = after.plays({part(500, first, 800.0)});
    CHECK_THAT(out.front(), WithinAbs(last, 0.05));
    CHECK_THAT(out[240], WithinAbs(-5.0, 1e-6));
}
