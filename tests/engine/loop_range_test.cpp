// SPDX-License-Identifier: AGPL-3.0-or-later

// The loop range (TR-18 to TR-20, SYNC-15): the part of the Timeline that is played round
// and round, without a window.

#include "../support/arrange.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;
using evenflow::test::copy_to_timeline;
using evenflow::test::TempFolder;

TEST_CASE("The loop range is saved with its switch, and an undo leaves the switch",
          "[engine][TR-18][PRJ-44]")
{
    TempFolder folder;
    Project project(folder.path());
    CHECK_FALSE(project.loops());
    CHECK(project_document(project).find("loop_range") == std::string::npos);
    const LoopRange range{.start = 3 * bar, .end = 5 * bar + 7};
    const ProjectSnapshot before = project.snapshot();
    project.set_loop_range(range);
    CHECK_FALSE(project.snapshot() == before);
    project.set_loops(true);

    const Project opened = read_project_document(project_document(project), folder.path());
    CHECK(opened.loop_range() == range);
    CHECK(opened.loops());

    project.restore(before);
    CHECK(project.loop_range() == LoopRange{});
    CHECK(project.loops());
    const ProjectSnapshot off = project.snapshot();
    project.set_loops(false);
    CHECK(project.snapshot() == off);
}

TEST_CASE("A loop range is a sixteenth note long at least", "[engine][TR-18]")
{
    TempFolder folder;
    Project project(folder.path());
    project.set_loop_range({.start = 5, .end = 5 + quarter / 4});
    CHECK_THROWS_AS(project.set_loop_range({.start = 5, .end = 4 + quarter / 4}),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_loop_range({.start = -1, .end = bar}), std::invalid_argument);
    CHECK_THROWS_AS(project.set_loop_range({.start = bar, .end = 0}), std::invalid_argument);
    CHECK(project.loop_range() == LoopRange{.start = 5, .end = 5 + quarter / 4});
}

TEST_CASE("The end of the loop range plays its start, and a thousand passes stay in time",
          "[engine][TR-19][TR-16][scenario-33]")
{
    struct Case {
        std::uint32_t block;
        Tempo tempo;
        LoopRange range;
        int passes;
    };
    const Case given = GENERATE(
        Case{16, Tempo::from_bpm(97.31), {bar + 11, 2 * bar + 1'000}, 3},
        Case{441, Tempo::from_bpm(120.0), {bar, 2 * bar}, 4},
        Case{4096, Tempo::from_bpm(133.7), {bar + 1, 2 * bar}, 4},
        Case{128, Tempo::from_bpm(999.0), {bar + 5, bar + 5 + LoopRange::least}, 1'000},
        Case{4096, Tempo::from_bpm(999.0), {bar + 5, bar + 5 + LoopRange::least}, 1'000});
    CAPTURE(given.block, given.tempo.hundredths_of_bpm());
    Notes rig(given.block, given.tempo);
    // One held all through, and one from within the range to after it.
    const ClipId source =
        rig.clip({{.pitch = 40, .start = 0, .length = 4 * bar, .velocity = 70},
                  {.pitch = 50, .start = bar + 6'000, .length = 9'000, .velocity = 80}},
                 4 * bar);
    rig.project.set_midi_clip_loop(copy_to_timeline(rig.project, source, rig.track, 0), false);
    rig.project.set_loop_range(given.range);
    rig.project.set_loops(true);
    rig.play(bar / 2); // from before it

    const Tick length = given.range.end - given.range.start;
    const auto at = [&](Tick tick) { return frame_of(tick, bar / 2, given.tempo); };
    rig.device.step(static_cast<std::size_t>(at(given.range.start + given.passes * length)));
    std::vector<Event> expected{{0, true, 40, 70}};
    for (int pass = 0; pass < given.passes; ++pass) {
        const Tick later = pass * length;
        const Tick from = std::max<Tick>(bar + 6'000, given.range.start);
        const Tick to = std::min<Tick>(bar + 15'000, given.range.end);
        expected.push_back({at(from + later), true, 50, 80});
        const std::int64_t round = at(given.range.end + later);
        if (pass + 1 < given.passes || to < given.range.end) {
            expected.push_back({at(to + later), false, 50, 0});
        }
        if (pass + 1 < given.passes) {
            expected.push_back({round, false, 40, 0});
            expected.push_back({round, true, 40, 70});
        }
    }
    std::ranges::sort(expected);
    CHECK(rig.heard() == expected);
}

TEST_CASE("Started after the end of the range it plays on, and switched on before it goes round",
          "[engine][TR-19]")
{
    Notes rig(128);
    const ClipId source =
        rig.clip({{.pitch = 60, .start = 0, .length = quarter, .velocity = 90}});
    for (int n = 0; n < 6; ++n) {
        rig.project.set_midi_clip_loop(copy_to_timeline(rig.project, source, rig.track, n * bar),
                                       false);
    }
    rig.project.set_loop_range({.start = bar, .end = 2 * bar});
    const auto starts = [&] {
        std::vector<std::int64_t> frames;
        for (const Event& event : rig.heard()) {
            if (event.on) {
                frames.push_back(event.frame);
            }
        }
        return frames;
    };
    SECTION("after its end")
    {
        rig.project.set_loops(true);
        rig.play(2 * bar);
        rig.device.step(static_cast<std::size_t>(5 * rate));
        CHECK(rig.engine.transport().state().tick > 4 * bar);
        CHECK(starts() == std::vector<std::int64_t>{0, 2 * rate, 4 * rate});
    }
    SECTION("switched on while it plays")
    {
        rig.play(0);
        rig.device.step(static_cast<std::size_t>(3 * rate));
        rig.project.set_loops(true);
        rig.engine.update(rig.project);
        rig.device.step(static_cast<std::size_t>(4 * rate));
        CHECK(rig.engine.transport().state().tick < 2 * bar);
        CHECK(rig.engine.transport().state().tick >= bar);
        // And off again.
        rig.project.set_loops(false);
        rig.engine.update(rig.project);
        rig.device.step(static_cast<std::size_t>(2 * rate));
        CHECK(rig.engine.transport().state().tick > 2 * bar);
        CHECK(starts() == std::vector<std::int64_t>{0, 2 * rate, 4 * rate, 6 * rate, 8 * rate});
    }
}

TEST_CASE("Audio sounds the same in each pass of the loop, whatever its kind",
          "[engine][TR-19][TR-16]")
{
    const std::uint32_t block = GENERATE(64U, 441U, 4096U);
    const int kind = GENERATE(0, 1, 2);
    CAPTURE(block, kind);
    Sound sound;
    // One the range starts in, and one that starts soon after.
    const ClipId first = copy_to_timeline(sound.project, sound.source, sound.track, 0);
    const ClipId second = copy_to_timeline(sound.project, sound.source, sound.track, 2 * bar);
    for (const ClipId clip : {first, second}) {
        if (kind == 0) {
            sound.project.set_clip_stretch(clip, false);
        } else {
            sound.project.set_clip_stretch_mode(clip, kind == 1 ? StretchMode::repitch
                                                                : StretchMode::high_quality);
        }
    }
    sound.project.set_loop_range({.start = 2 * bar - quarter / 2, .end = 3 * bar});
    sound.project.set_loops(true);
    constexpr auto pass = static_cast<std::size_t>(2 * rate + rate / 4);
    const std::vector<float> heard =
        sound.render(3 * pass, block, 2 * bar - quarter / 2);
    double worst = 0.0;
    for (std::size_t n = fade; n < pass; ++n) {
        for (const std::size_t later : {pass, 2 * pass}) {
            worst = std::max(worst, std::abs(static_cast<double>(heard[n])
                                             - static_cast<double>(heard[later + n])));
        }
    }
    CHECK(worst < 1.0e-4);
    // Where it goes round there is no gap.
    const auto loudest = [&](std::size_t from) {
        float most = 0.0F;
        for (std::size_t n = from; n < from + 64; ++n) {
            most = std::max(most, std::abs(heard[n]));
        }
        return most;
    };
    for (std::size_t n = pass - 512; n < pass + 2'048; n += 64) {
        CAPTURE(n);
        CHECK(loudest(n) > 0.05F);
    }
}

TEST_CASE("The clips of the Grid play on in their own time while the Timeline goes round",
          "[engine][TR-20]")
{
    const std::uint32_t block = GENERATE(128U, 4096U);
    const auto heard = [block](bool loops) {
        Notes rig(block, Tempo::from_bpm(117.0));
        rig.project.set_launch_quantization(LaunchQuantization::none());
        const ClipId clip =
            rig.clip({{.pitch = 60, .start = 0, .length = quarter + 11, .velocity = 90},
                      {.pitch = 62, .start = 2 * quarter + 5, .length = quarter, .velocity = 80}});
        rig.project.set_loop_range({.start = quarter, .end = 3 * quarter + 77});
        rig.project.set_loops(loops);
        rig.play(0);
        REQUIRE(rig.engine.launch_clip(rig.track, clip));
        rig.device.step(static_cast<std::size_t>(9 * rate));
        CHECK((rig.engine.transport().state().tick < bar) == loops);
        return rig.heard();
    };
    CHECK(heard(true) == heard(false));
}
