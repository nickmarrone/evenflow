// SPDX-License-Identifier: AGPL-3.0-or-later

// The models as the app makes and connects them, without its window.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_models.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using evenflow::test::TempFolder;
using namespace evenflow::app;
using namespace evenflow::engine;

namespace {

constexpr Tick bar = 4 * ticks_per_quarter_note;

struct Rig {
    TempFolder scratch;
    TempFolder settings;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    int asked = 0; // how often for the ports that the audio runs on
    ProjectModels models{session, engine, catalog, settings.path(), [this] {
                             ++asked;
                             return DevicePorts{{{"Pitch", 5.0}}, {}, {}};
                         }};
};

} // namespace

TEST_CASE("Clips that move with the automation of a CV level ask what its output can put out",
          "[app][TED-17][TED-19]")
{
    Rig rig;
    OpenProjectModels& open = rig.models.open();
    Project& project = rig.session.project();
    const TrackId keys = project.tracks().at(open.grid.add_midi_track()).id;
    const DeviceId level = project.add_device(keys, CvLevelDevice{.output = "Pitch"});
    const ClipId clip = project.create_midi_clip_at(keys, 0, bar);
    project.set_automation(CvLevelDestination{level},
                           {{.tick = 0, .value = 1.0}, {.tick = bar, .value = 4.0}});

    open.timeline_editor.select(clip);
    rig.asked = 0;
    const CopiedClips copied = open.timeline_editor.copied();
    CHECK(rig.asked > 0);

    rig.asked = 0;
    REQUIRE(open.grid.put_clips(copied, 0, 0).empty());
    const Slot& slot = project.track(keys).slots.at(0);
    REQUIRE_FALSE(slot.empty());
    CHECK(slot.clip->automation.size() == 1);
    CHECK(rig.asked > 0);
}

TEST_CASE("A time selection takes the lanes along that are open", "[app][TED-15]")
{
    Rig rig;
    OpenProjectModels& open = rig.models.open();
    Project& project = rig.session.project();
    const TrackId keys = project.tracks().at(open.grid.add_midi_track()).id;
    (void)project.create_midi_clip_at(keys, 0, bar);
    const ModulationDestination volume = TrackVolumeDestination{keys};
    project.set_automation(volume, {{.tick = 0, .value = -20.0}, {.tick = bar, .value = -10.0}});
    open.timeline_editor.set_automation_follows(false);
    const std::size_t row = open.grid.track_position(keys).value();
    open.timeline_editor.select_time(0, bar, row, row);
    REQUIRE(open.timeline_editor.copied().rows.size() == 1);
    CHECK(open.timeline_editor.copied().rows[0].automation.empty());

    REQUIRE(open.lanes.show(volume).empty());
    CHECK(open.timeline_editor.copied().rows[0].automation.size() == 1);
}

TEST_CASE("Another Project has models of its own, and those of the app stay", "[app][PRJ-31]")
{
    Rig rig;
    CHECK(rig.models.opened() == nullptr);
    (void)rig.models.open().grid.add_midi_track();
    const ChainModel* const chain = &rig.models.chain;

    rig.models.close();
    CHECK(rig.models.opened() == nullptr);
    rig.session.start_new(rig.scratch.path() / "Second");
    OpenProjectModels& open = rig.models.open();
    CHECK(rig.models.opened() == &open);
    CHECK(&open.grid == &rig.session.grid());
    CHECK(&open.mixer == &rig.session.mixer());
    CHECK(&rig.models.chain == chain);
    // The window is made anew over the same Project too.
    OpenProjectModels& again = rig.models.open();
    CHECK(&again.grid == &rig.session.grid());
}
