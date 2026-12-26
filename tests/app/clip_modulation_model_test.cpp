// SPDX-License-Identifier: AGPL-3.0-or-later

// Clip Modulation among a track's Sources (CLM-1, CLM-2, CLM-5), without widgets.

#include "../engine/wav_writer.hpp"
#include "../support/mappings.hpp"

#include "module_views.hpp"

#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <string>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::TempFolder;
using evenflow::test::mappings_of;
namespace engine = evenflow::engine;
using evenflow::test::of_kind;

namespace {

struct Rig {
    TempFolder scratch;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    ModulationModel modulation{session, engine};
    TrackId track{};

    Rig()
    {
        const std::size_t place = session.grid().add_midi_track("Keys");
        session.grid().select_track(place);
        track = session.project().tracks().at(place).id;
    }
    ModulationModel::Target on(std::optional<TrackId> owner)
    {
        return {.project = session.generation(), .track = owner};
    }
};

} // namespace

TEST_CASE("Clip Modulation is added to a track as any Source, listed and coloured",
          "[app][CLM-1][MOD-23]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.on(rig.track), engine::ClipModulation{}).empty());
    CHECK(rig.session.history().undo_name() == "Add Clip Modulation");
    const ModulationModel::View view = rig.modulation.view();
    REQUIRE(of_kind<engine::ClipModulation>(view).size() == 1);
    const ModulatorId id = of_kind<engine::ClipModulation>(view)[0].id;
    CHECK(of_kind<engine::ClipModulation>(view)[0].name == "Clip Modulation 1");
    CHECK(view.selected == ModulationSource{id});
    CHECK(rig.modulation.tag_of(id) == "C1");
    CHECK(rig.modulation.kind_of(id) == look::Source::clip_modulation);
    const auto groups = rig.modulation.source_groups(view);
    REQUIRE(groups[0].items.size() == 1);
    CHECK(groups[0].items[0].tag == "C1");

    CHECK(rig.modulation.set_setting(id, ModulatorSetting::level, 0.5, {}).empty());
    CHECK(rig.session.project().modulator(id).level == 0.5);

    // It has the curves of its own track's clips.
    CHECK_FALSE(rig.modulation.move_modulator(rig.on(rig.track), id, rig.on(std::nullopt)).empty());
    CHECK(rig.session.project().modulator_track(id) == rig.track);

    for (std::size_t n = 1; n < ClipModulation::most; ++n) {
        REQUIRE(rig.modulation.add_module(rig.on(rig.track), engine::ClipModulation{}).empty());
    }
    CHECK_FALSE(rig.modulation.can_add_clip_modulation(rig.on(rig.track)));
    CHECK_FALSE(rig.modulation.add_module(rig.on(rig.track), engine::ClipModulation{}).empty());
    CHECK_FALSE(rig.modulation.duplicate_modulator(rig.on(rig.track), id, false).empty());
    CHECK(of_kind<engine::ClipModulation>(rig.modulation.view()).size() == ClipModulation::most);
    for (const std::optional<TrackId> owner : {std::optional<TrackId>{}, std::optional(main_track)}) {
        CHECK_FALSE(rig.modulation.takes_clip_modulation(rig.on(owner)));
        CHECK_FALSE(rig.modulation.add_module(rig.on(owner), engine::ClipModulation{}).empty());
    }
}

TEST_CASE("Removing Clip Modulation is one step, with its mappings and curves", "[app][CLM-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.on(rig.track), engine::ClipModulation{}).empty());
    const ModulatorId id = rig.session.project().clip_modulation(rig.track).front();
    ClipId clip{};
    REQUIRE(rig.session.editor()
                .edit("Draw",
                      [&] {
                          Project& project = rig.session.project();
                          clip = project.create_midi_clip(rig.track, 0).id;
                          project.set_clip_curve(clip, id, {{.tick = 0, .value = 0.5}});
                          project.add_offset(id, TrackVolumeDestination{rig.track}, 0.5);
                      })
                .empty());
    REQUIRE(rig.modulation.remove_modulator(rig.on(rig.track), id).empty());
    CHECK(rig.session.history().undo_name() == "Remove Clip Modulation");
    CHECK(rig.session.project().clip_curves(clip).empty());
    CHECK(mappings_of(rig.session.project()).empty());
    rig.session.history().undo();
    CHECK(rig.session.project().clip_curves(clip).size() == 1);
    CHECK(mappings_of(rig.session.project()).size() == 1);
}
