// SPDX-License-Identifier: AGPL-3.0-or-later

// Places on the Timeline (TLN-14 to TLN-17): named points that are kept in the document, move
// with the music, are gone to on a boundary, and may end playing.

#include "../support/arrange.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;
using evenflow::test::copy_to_timeline;
using evenflow::test::TempFolder;

namespace {

constexpr LaunchQuantization one_bar{};

// Held for four bars from the start, and a note on each of two quarters from `place` on.
void put_clips(Notes& rig, Tick place)
{
    const ClipId held = rig.clip({{.pitch = 40, .start = 0, .length = 4 * bar, .velocity = 70}},
                                 4 * bar);
    rig.project.set_midi_clip_loop(copy_to_timeline(rig.project, held, rig.track, 0), false);
    const ClipId there =
        rig.clip({{.pitch = 80, .start = 0, .length = 100, .velocity = 90},
                  {.pitch = 81, .start = quarter + 7, .length = 100, .velocity = 91}});
    rig.project.set_midi_clip_loop(copy_to_timeline(rig.project, there, rig.track, place), false);
}

std::vector<Tick> ticks(const Project& project)
{
    std::vector<Tick> at;
    for (const Place& place : project.places()) {
        at.push_back(place.at);
    }
    return at;
}

} // namespace

TEST_CASE("Places are added, moved, named and removed, saved and undone", "[engine][TLN-14][TLN-17]")
{
    TempFolder folder;
    Project project(folder.path());
    CHECK(project_document(project).find("\"places\"") == std::string::npos);
    const ProjectSnapshot before = project.snapshot();
    const PlaceId drop = project.add_place(8 * bar, "Drop");
    const PlaceId verse = project.add_place(bar + 5, "Verse");
    CHECK_FALSE(project.snapshot() == before);
    CHECK(ticks(project) == std::vector<Tick>{bar + 5, 8 * bar});
    project.move_place(verse, 9 * bar);
    CHECK(ticks(project) == std::vector<Tick>{8 * bar, 9 * bar});
    CHECK(project.places().back().id == verse);
    project.rename_place(drop, "Break");
    project.set_place_colour(drop, Colour{1, 2, 3});
    project.set_place_stops(verse, true);

    // One on a tick, and none before the start.
    CHECK_THROWS_AS(project.add_place(8 * bar, "Again"), std::invalid_argument);
    CHECK_THROWS_AS(project.add_place(-1, "Early"), std::invalid_argument);
    CHECK_THROWS_AS(project.move_place(drop, 9 * bar), std::invalid_argument);
    project.move_place(drop, 8 * bar); // where it is
    CHECK_THROWS_AS(project.rename_place(PlaceId{999}, "None"), std::out_of_range);

    const Project opened = read_project_document(project_document(project), folder.path());
    CHECK(opened.places() == project.places());
    REQUIRE(opened.place(drop) != nullptr);
    CHECK(opened.place(drop)->name == "Break");
    CHECK(opened.place(drop)->colour == Colour{1, 2, 3});
    CHECK(opened.place(verse)->stops);

    project.remove_place(drop);
    CHECK(project.place(drop) == nullptr);
    CHECK_THROWS_AS(project.remove_place(drop), std::out_of_range);
    project.restore(before);
    CHECK(project.places().empty());
}

TEST_CASE("Time that is inserted or removed moves places with the music", "[engine][TLN-14][TED-16]")
{
    TempFolder folder;
    Project project(folder.path());
    for (const Tick at : {bar, 2 * bar, 3 * bar, 4 * bar}) {
        project.add_place(at, "Place");
    }
    project.insert_time(2 * bar, 100);
    CHECK(ticks(project)
          == std::vector<Tick>{bar, 2 * bar + 100, 3 * bar + 100, 4 * bar + 100});
    project.remove_time(2 * bar, 2 * bar + 100);
    CHECK(ticks(project) == std::vector<Tick>{bar, 2 * bar, 3 * bar, 4 * bar});
    // What is taken out takes its own places with it, and what comes after it lands there.
    project.remove_time(2 * bar, 4 * bar);
    CHECK(ticks(project) == std::vector<Tick>{bar, 2 * bar});
}

TEST_CASE("A place is gone to on the sample of the next boundary", "[engine][TLN-15][TR-16]")
{
    const std::uint32_t block = GENERATE(16U, 441U, 4096U);
    CAPTURE(block);
    const Tempo tempo = Tempo::from_bpm(97.31);
    const Tick place = 8 * bar + 1'000; // on no boundary itself
    Notes rig(block, tempo);
    put_clips(rig, place);
    rig.play(0);
    rig.device.step(static_cast<std::size_t>(frame_of(bar + quarter, 0, tempo)));
    REQUIRE(rig.engine.transport().go(place, one_bar));
    rig.device.step(block);
    // It waits visibly until then.
    const TransportState waits = rig.engine.transport().state();
    CHECK(waits.goes_to == place);
    CHECK(waits.leaves_at == 2 * bar);
    CHECK(waits.tick < 2 * bar);
    rig.device.step(static_cast<std::size_t>(3 * rate));
    CHECK_FALSE(rig.engine.transport().state().goes_to);

    const std::int64_t left = frame_of(2 * bar, 0, tempo);
    // On from there it is as far as it would have been, to the part of a tick.
    const auto at = [&](Tick after) { return frame_of(2 * bar + after, 0, tempo); };
    CHECK(rig.heard()
          == std::vector<Event>{{0, true, 40, 70},
                                {left, false, 40, 0},
                                {left, true, 80, 90},
                                {at(100), false, 80, 0},
                                {at(quarter + 7), true, 81, 91},
                                {at(quarter + 107), false, 81, 0}});
    // Stop goes back to where it was last gone to (TR-21).
    REQUIRE(rig.engine.transport().stop());
    rig.device.step(block);
    REQUIRE(rig.engine.transport().stop());
    rig.device.step(block);
    CHECK(rig.engine.transport().state().tick == place);
}

TEST_CASE("Stopped, a place is gone to at once, and one that is waited for may be let go",
          "[engine][TLN-15]")
{
    Notes rig(128);
    rig.engine.update(rig.project);
    rig.device.start();
    REQUIRE(rig.engine.transport().go(8 * bar, one_bar));
    rig.device.step(128);
    CHECK(rig.engine.transport().state().tick == 8 * bar);
    CHECK_FALSE(rig.engine.transport().state().goes_to);

    REQUIRE(rig.engine.transport().play());
    rig.device.step(1'280);
    REQUIRE(rig.engine.transport().go(bar, one_bar));
    rig.device.step(128);
    CHECK(rig.engine.transport().state().goes_to == bar);
    REQUIRE(rig.engine.transport().stay());
    rig.device.step(static_cast<std::size_t>(3 * rate));
    CHECK_FALSE(rig.engine.transport().state().goes_to);
    CHECK(rig.engine.transport().state().tick > 9 * bar);
    // Stopped while it waits, it is there.
    REQUIRE(rig.engine.transport().go(bar, one_bar));
    REQUIRE(rig.engine.transport().stop());
    rig.device.step(256);
    CHECK(rig.engine.transport().state().tick == bar);
}

TEST_CASE("The end of the loop range is a boundary for going to a place", "[engine][TLN-15][TR-19]")
{
    const Tick place = 8 * bar;
    Notes rig(441);
    put_clips(rig, place);
    rig.project.set_loop_range({.start = bar, .end = 2 * bar});
    rig.project.set_loops(true);
    rig.play(bar);
    rig.device.step(static_cast<std::size_t>(rate / 2));
    // Of eight bars, there is none within the range.
    REQUIRE(rig.engine.transport().go(place, {.grid = QuantizationGrid::eight_bars}));
    rig.device.step(static_cast<std::size_t>(2 * rate));
    const std::int64_t left = 2 * rate; // a bar at 120 BPM
    const std::vector<Event> heard = rig.heard();
    REQUIRE(heard.size() >= 3);
    CHECK(heard[1] == Event{left, false, 40, 0});
    CHECK(heard[2] == Event{left, true, 80, 90});
}

TEST_CASE("Playing ends on the sample of a place that says so, and goes on from there",
          "[engine][TLN-17]")
{
    const std::uint32_t block = GENERATE(16U, 480U, 4096U);
    CAPTURE(block);
    const Tick place = 2 * bar;
    Notes rig(block);
    put_clips(rig, 8 * bar);
    const PlaceId here = rig.project.add_place(place, "End");
    SECTION("a place alone does nothing")
    {
        rig.play(0);
        rig.device.step(static_cast<std::size_t>(5 * rate));
        CHECK(rig.engine.transport().state().playing);
    }
    SECTION("with Stop here it ends playing")
    {
        rig.project.set_place_stops(here, true);
        rig.play(0);
        rig.device.step(static_cast<std::size_t>(5 * rate));
        CHECK_FALSE(rig.engine.transport().state().playing);
        CHECK(rig.engine.transport().state().tick == place);
        CHECK(rig.heard() == std::vector<Event>{{0, true, 40, 70}, {4 * rate, false, 40, 0}});
        REQUIRE(rig.engine.transport().play());
        rig.device.step(static_cast<std::size_t>(rate));
        CHECK(rig.engine.transport().state().playing);
        CHECK(rig.engine.transport().state().tick > place);
    }
    SECTION("an export goes past it")
    {
        rig.project.set_place_stops(here, true);
        rig.engine.set_stops_at_places(false);
        rig.play(0);
        rig.device.step(static_cast<std::size_t>(5 * rate));
        CHECK(rig.engine.transport().state().playing);
    }
}
