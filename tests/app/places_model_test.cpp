// SPDX-License-Identifier: AGPL-3.0-or-later

// Places on the Timeline without a window (TLN-14 to TLN-17).

#include "../engine/wav_writer.hpp"

#include <evenflow/app/places_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;

namespace {

constexpr Tick bar = 4 * ticks_per_quarter_note;

struct Rig {
    evenflow::test::TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    ProjectEditor editor{project, engine};
    PlacesModel places{editor, engine};
    OfflineRenderer renderer{
        engine, {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};

    Rig()
    {
        engine.update(project);
        run();
    }
    void run(std::size_t frames = 960) { (void)renderer.render(frames); }
    [[nodiscard]] Tick now() { return engine.transport().state().tick; }
    [[nodiscard]] std::vector<std::string> names() const
    {
        std::vector<std::string> found;
        for (const auto& place : places.places()) {
            found.push_back(place.name);
        }
        return found;
    }
};

} // namespace

TEST_CASE("Places are edited, each a step of its own", "[app][TLN-14][TLN-17]")
{
    Rig rig;
    REQUIRE(rig.engine.transport().play());
    rig.run(96'000); // a bar, and it plays on
    CHECK(rig.places.add_here().empty());
    REQUIRE(rig.places.places().size() == 1);
    CHECK(rig.places.places()[0].at == rig.now());
    CHECK_FALSE(rig.places.add_here().empty()); // one is there
    CHECK(rig.places.add(3 * bar).empty());
    CHECK(rig.names() == std::vector<std::string>{"Place 1", "Place 2"});

    const PlaceId second = rig.places.places()[1].id;
    CHECK(rig.places.rename(second, "Drop").empty());
    CHECK(rig.places.set_stops(second, true).empty());
    CHECK(rig.places.set_colour(second, Colour{9, 8, 7}).empty());
    // Not onto the other.
    CHECK(rig.places.move(second, rig.places.places()[0].at) == 3 * bar);
    CHECK(rig.places.move(second, 5) == 5);
    CHECK(rig.names() == std::vector<std::string>{"Drop", "Place 2"});
    CHECK(rig.places.places()[0].stops);
    CHECK(rig.places.places()[0].colour == Colour{9, 8, 7});
    CHECK(rig.places.remove(second).empty());
    CHECK(rig.names() == std::vector<std::string>{"Place 1"});
    REQUIRE(rig.editor.undo());
    REQUIRE(rig.editor.undo());
    CHECK(rig.places.places()[1].at == 3 * bar);
}

TEST_CASE("The next and the previous place are gone to, from the one that is waited for",
          "[app][TLN-15][TLN-16]")
{
    Rig rig;
    for (const Tick at : {2 * bar, 4 * bar, 6 * bar}) {
        REQUIRE(rig.places.add(at).empty());
    }
    CHECK_FALSE(rig.places.go_to_previous());
    CHECK(rig.places.go_to_next());
    rig.run();
    CHECK(rig.now() == 2 * bar);
    CHECK(rig.places.go_to_number(2));
    rig.run();
    CHECK(rig.now() == 6 * bar);
    CHECK_FALSE(rig.places.go_to_next());
    CHECK_FALSE(rig.places.go_to_number(3));
    CHECK(rig.places.go_to_previous());
    rig.run();
    CHECK(rig.now() == 4 * bar);

    REQUIRE(rig.engine.transport().play());
    rig.run(9'600); // less than a beat, so the one before is meant
    CHECK(rig.places.go_to_previous());
    rig.run();
    REQUIRE(rig.places.waiting());
    CHECK(rig.places.waiting()->place.at == 2 * bar);
    CHECK(rig.places.waiting()->left > 0);
    CHECK(rig.places.places()[0].waits);
    CHECK(rig.now() < 5 * bar);
    // On from the one that waits.
    CHECK(rig.places.go_to_next());
    rig.run();
    CHECK(rig.places.waiting()->place.at == 4 * bar);
    // Once more, and it is let go.
    rig.places.go(rig.places.places()[1].id);
    rig.run();
    CHECK_FALSE(rig.places.waiting());
    rig.places.go(rig.places.places()[0].id);
    rig.run(96'000);
    CHECK_FALSE(rig.places.waiting());
    CHECK(rig.now() >= 2 * bar);
    CHECK(rig.now() < 3 * bar);
}

TEST_CASE("The loop range is set from a place to the next one, or to the end of the Timeline",
          "[app][TLN-16]")
{
    Rig rig;
    REQUIRE(rig.places.add(bar).empty());
    REQUIRE(rig.places.add(3 * bar).empty());
    const auto places = rig.places.places();
    CHECK(rig.places.loop_from(places[0].id).empty());
    CHECK(rig.project.loop_range() == LoopRange{.start = bar, .end = 3 * bar});
    CHECK_FALSE(rig.places.loop_from(places[1].id).empty());
    const TrackId track = rig.project.add_midi_track("Notes");
    rig.project.create_midi_clip_at(track, 3 * bar, 2 * bar);
    CHECK(rig.places.loop_from(places[1].id).empty());
    CHECK(rig.project.loop_range() == LoopRange{.start = 3 * bar, .end = 5 * bar});
}
