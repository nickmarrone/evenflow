// SPDX-License-Identifier: AGPL-3.0-or-later

// The LFOs of a track and of the Project, the mapping workflow and the modulation panel (MOD-6,
// MOD-10, UI-5, LFO-1), and the mixer's modulated mark, without widgets.

#include "../engine/wav_writer.hpp"
#include "../support/mappings.hpp"

#include "module_views.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <variant>

using namespace evenflow::app;
using Catch::Approx;
using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::LfoCycle;
using evenflow::engine::LfoWaveform;
using evenflow::engine::ModulationAmount;
using evenflow::engine::ModulationDestination;
using evenflow::engine::ModulationMode;
using evenflow::engine::ModulationSource;
using evenflow::engine::NoteFeel;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::PitchGateDevice;
using evenflow::engine::TrackVolumeDestination;
using evenflow::engine::VoiceOutput;
using evenflow::engine::VoiceSource;
using evenflow::test::TempFolder;
using LfoSetting = evenflow::engine::LfoSetting;
using evenflow::test::mappings_of;
namespace engine = evenflow::engine;
using evenflow::test::of_kind;
using evenflow::test::place_of;

namespace {

struct Rig {
    TempFolder scratch;
    Engine engine;
    std::chrono::steady_clock::time_point now{};
    ProjectSession session{engine, scratch.path() / "Untitled", {}, [this] { return now; }};
    ModulationModel modulation{session, engine};
    std::size_t first = 0;
    std::size_t second = 0;

    Rig()
    {
        first = session.grid().add_audio_track();
        second = session.grid().add_audio_track();
        session.grid().rename_track(first, "Drums");
        session.grid().rename_track(second, "Bass");
        session.grid().select_track(first);
    }

    evenflow::engine::TrackId id(std::size_t track) { return session.project().tracks().at(track).id; }
    ModulationModel::Target target(std::size_t track)
    {
        return {session.generation(), id(track)};
    }
    ModulationModel::Target the_project() { return {session.generation(), std::nullopt}; }
    std::vector<ModulationAmount> amounts() { return mappings_of(session.project()); }
    // Maps a new LFO of the first track to the volume of `track`.
    evenflow::engine::AmountId map_volume(std::size_t track)
    {
        REQUIRE(modulation.add_module(target(first), engine::Lfo{}).empty());
        modulation.start_mapping(*modulation.view().selected);
        REQUIRE(modulation.click_track_volume(id(track)).empty());
        return amounts().back().id;
    }
};

} // namespace

TEST_CASE("The modulation area shows the selected track's LFOs", "[app][UI-5][LFO-1]")
{
    Rig rig;
    rig.session.grid().clear_selection();
    CHECK_FALSE(rig.modulation.view().track);

    rig.session.grid().select_track(rig.first);
    auto view = rig.modulation.view();
    REQUIRE(view.track == rig.target(rig.first));
    CHECK(view.track_name == "Drums");
    CHECK(of_kind<engine::Lfo>(view).empty());
    CHECK_FALSE(view.selected);

    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    view = rig.modulation.view();
    REQUIRE(of_kind<engine::Lfo>(view).size() == 2);
    CHECK(of_kind<engine::Lfo>(view)[0].name == "LFO 1");
    CHECK(of_kind<engine::Lfo>(view)[1].name == "LFO 2");
    CHECK(of_kind<engine::Lfo>(view)[0].settings().synced);
    CHECK(of_kind<engine::Lfo>(view)[0].settings().waveform == LfoWaveform::sine);
    // A new LFO is the selected one, whose Amounts the panel lists.
    REQUIRE(view.selected);
    CHECK(*view.selected == ModulationSource{of_kind<engine::Lfo>(view)[1].id});
    CHECK(view.selected_name == "LFO 2");
    CHECK(rig.session.has_unsaved_changes());

    // The other track has its own.
    rig.session.grid().select_track(rig.second);
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).empty());
    CHECK_FALSE(rig.modulation.view().selected);
}

TEST_CASE("The Sources are listed by group, with their tags and how much they move",
          "[app][UI-90][MOD-23]")
{
    using Kind = ModulationModel::SourceGroup::Kind;
    Rig rig;
    const auto groups = [&rig] { return rig.modulation.source_groups(rig.modulation.view()); };
    REQUIRE(rig.modulation.add_module(rig.the_project(), engine::Lfo{}).empty());
    rig.map_volume(rig.second);
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Envelope{}).empty());

    // An Audio Track has no notes.
    auto shown = groups();
    REQUIRE(shown.size() == 2);
    CHECK(shown[0].kind == Kind::track);
    CHECK(shown[0].of == "Drums");
    CHECK(shown[0].target == rig.target(rig.first));
    REQUIRE(shown[0].items.size() == 2);
    CHECK(shown[0].items[0].tag == "L2");
    CHECK(shown[0].items[0].name == "LFO 2");
    CHECK(shown[0].items[0].mappings == 1);
    CHECK(shown[0].items[1].tag == "E1");
    CHECK(shown[0].items[1].mappings == 0);
    CHECK(shown[1].kind == Kind::project);
    REQUIRE(shown[1].items.size() == 1);
    CHECK(shown[1].items[0].tag == "L1");

    const std::size_t midi = rig.session.grid().add_midi_track();
    rig.session.grid().select_track(midi);
    shown = groups();
    REQUIRE(shown.size() == 3);
    CHECK(shown[0].items.empty());
    CHECK(shown[1].kind == Kind::notes);
    REQUIRE(shown[1].items.size() == 7); // three, and the four of its expression
    CHECK(shown[1].items[0].tag == "N1");
    CHECK(shown[1].items[6].tag == "N8");

    rig.session.grid().clear_selection();
    shown = groups();
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].kind == Kind::project);
}

TEST_CASE("Picking an LFO and clicking its track's volume maps an Offset", "[app][MOD-10][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;

    // Clicking a volume does nothing until a Source is picked.
    CHECK_FALSE(rig.modulation.mapping());
    CHECK_FALSE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());
    CHECK(rig.amounts().empty());

    rig.modulation.start_mapping(lfo);
    CHECK(rig.modulation.mapping());
    CHECK(rig.modulation.view().mapping);
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());
    // One click maps once: the workflow ends with it.
    CHECK_FALSE(rig.modulation.mapping());

    REQUIRE(rig.amounts().size() == 1);
    const ModulationAmount amount = rig.amounts()[0];
    CHECK(amount.source == ModulationSource{lfo});
    CHECK(std::get<TrackVolumeDestination>(amount.destination).track == rig.id(rig.first));
    CHECK(amount.mode == ModulationMode::offset);
    CHECK(amount.strength == ModulationAmount::default_strength);

    const auto view = rig.modulation.view();
    REQUIRE(view.amounts.size() == 1);
    CHECK(view.amounts[0].id == amount.id);
    CHECK(view.amounts[0].destination == "Drums: Volume");
    CHECK(view.amounts[0].strength == Approx(0.25));
    CHECK(view.amounts[0].curve == 0.0);
    CHECK_FALSE(view.amounts[0].unipolar);
    CHECK(view.amounts[0].mode == ModulationMode::offset);
    CHECK(rig.session.history().undo_name() == "Map Modulation");

    // Mapping again adds another Amount: there is no limit (MOD-9).
    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());
    CHECK(rig.modulation.view().amounts.size() == 2);
}

TEST_CASE("The Project's LFOs are shown with any track selected and with none",
          "[app][UI-5][LFO-1][MOD-11]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    rig.session.grid().clear_selection();
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).empty());
    CHECK(rig.modulation.view().project == rig.the_project());

    REQUIRE(rig.modulation.add_module(rig.modulation.view().project, engine::Lfo{}).empty());
    auto view = rig.modulation.view();
    REQUIRE(of_kind<engine::Lfo>(view).size() == 1);
    CHECK(of_kind<engine::Lfo>(view)[0].name == "Project LFO 2");
    CHECK(of_kind<engine::Lfo>(view)[0].target == rig.the_project());
    CHECK(view.selected == ModulationSource{of_kind<engine::Lfo>(view)[0].id});
    const auto lfo = of_kind<engine::Lfo>(view)[0].id;
    CHECK(rig.session.history().undo_name() == "Add LFO");

    // Before the track's own.
    rig.session.grid().select_track(rig.first);
    view = rig.modulation.view();
    REQUIRE(of_kind<engine::Lfo>(view).size() == 2);
    CHECK(of_kind<engine::Lfo>(view)[0].id == lfo);
    CHECK(of_kind<engine::Lfo>(view)[1].name == "LFO 1");
    CHECK(of_kind<engine::Lfo>(view)[1].target == rig.target(rig.first));

    // An LFO is removed where it is, and nowhere else.
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 2.0).empty());
    CHECK(of_kind<engine::Lfo>(rig.modulation.view())[0].settings().rate_hz == 2.0);
    for (const auto track : {rig.first, rig.second}) {
        rig.modulation.start_mapping(lfo);
        REQUIRE(rig.modulation.click_track_volume(rig.id(track)).empty());
    }
    CHECK(rig.amounts().size() == 2);
    CHECK_FALSE(rig.modulation.remove_modulator(rig.target(rig.first), lfo).empty());
    REQUIRE(rig.modulation.remove_modulator(rig.the_project(), lfo).empty());
    CHECK(rig.amounts().empty());
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).size() == 1);
    REQUIRE(rig.session.undo());
    CHECK(rig.amounts().size() == 2);
}

TEST_CASE("An LFO of one track is mapped to another while that one is shown",
          "[app][MOD-10][MOD-11][MOD-12]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    CHECK(rig.modulation.view().mapping_source.empty());
    rig.modulation.start_mapping(lfo);

    // Selecting the other track keeps the Source picked, and says which it is.
    rig.session.grid().select_track(rig.second);
    auto view = rig.modulation.view();
    CHECK(view.mapping == ModulationSource{lfo});
    CHECK(view.mapping_source == "Drums: LFO 1");
    CHECK(of_kind<engine::Lfo>(view).empty());
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.second)).empty());
    REQUIRE(rig.amounts().size() == 1);
    CHECK(rig.amounts()[0].source == ModulationSource{lfo});

    rig.session.grid().select_track(rig.first);
    view = rig.modulation.view();
    REQUIRE(view.amounts.size() == 1);
    CHECK(view.amounts[0].destination == "Bass: Volume");

    // Undo restores the Amount that went with the Destination's track.
    rig.session.grid().remove_track(rig.second);
    CHECK(rig.amounts().empty());
    REQUIRE(rig.session.undo());
    REQUIRE(rig.amounts().size() == 1);
    CHECK(rig.amounts()[0].source == ModulationSource{lfo});

    // A Project LFO names itself.
    REQUIRE(rig.modulation.add_module(rig.the_project(), engine::Lfo{}).empty());
    rig.modulation.start_mapping(of_kind<engine::Lfo>(rig.modulation.view()).at(0).id);
    CHECK(rig.modulation.view().mapping_source == "Project LFO 2");
}

TEST_CASE("Mapping can be cancelled", "[app][MOD-10]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;

    rig.modulation.start_mapping(lfo);
    rig.modulation.cancel_mapping();
    CHECK_FALSE(rig.modulation.mapping());
    CHECK_FALSE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());

    // An LFO removed while mapping maps nothing.
    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.remove_modulator(rig.target(rig.first), lfo).empty());
    CHECK_FALSE(rig.modulation.mapping());
    CHECK_FALSE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());
    CHECK(rig.amounts().empty());
}

TEST_CASE("Clicking the level of a CV level device maps an Offset to it",
          "[app][MOD-10][MOD-13][UI-5]")
{
    Rig rig;
    using evenflow::engine::CvLevelDestination;
    using evenflow::engine::CvLevelDevice;
    const auto device = rig.session.project().add_device(rig.id(rig.first), CvLevelDevice{});
    const auto sends = rig.session.project().add_device(
        rig.id(rig.first), CvLevelDevice{.output = "Mod", .level_volts = 0.0});
    const auto others = rig.session.project().add_device(rig.id(rig.second), CvLevelDevice{});
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;

    CHECK_FALSE(rig.modulation.click_cv_level(device).empty()); // no Source yet

    for (const auto target : {device, sends}) {
        rig.modulation.start_mapping(lfo);
        REQUIRE(rig.modulation.click_cv_level(target).empty());
        CHECK_FALSE(rig.modulation.mapping());
    }
    REQUIRE(rig.amounts().size() == 2);
    CHECK(rig.amounts()[0].source == ModulationSource{lfo});
    CHECK(rig.amounts()[0].destination == ModulationDestination{CvLevelDestination{device}});
    CHECK(rig.amounts()[0].strength == ModulationAmount::default_strength);
    const auto view = rig.modulation.view();
    REQUIRE(view.amounts.size() == 2);
    CHECK(view.amounts[0].destination == "Drums: CV level");
    CHECK(view.amounts[1].destination == "Drums: CV level (Mod)");

    // Another track's is mapped too; one that is gone is refused.
    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_cv_level(others).empty());
    CHECK(rig.modulation.view().amounts.at(2).destination == "Bass: CV level");
    rig.session.project().remove_device(rig.id(rig.first), sends);
    rig.modulation.start_mapping(lfo);
    CHECK_FALSE(rig.modulation.click_cv_level(sends).empty());
    CHECK_FALSE(rig.modulation.mapping());
    CHECK(rig.amounts().size() == 2);
}

TEST_CASE("A CV level tells what is mapped to it, and Invert turns each over",
          "[app][TOOL-34][TOOL-45]")
{
    Rig rig;
    const auto device = rig.session.project().add_device(
        rig.id(rig.first), evenflow::engine::CvLevelDevice{.output = "Mod"});
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    REQUIRE(rig.modulation.add_module(rig.target(rig.second), engine::RandomModulator{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    const evenflow::engine::CvLevelDestination level{device};
    CHECK(rig.modulation.mappings_to(level).empty());
    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_cv_level(device).empty());
    const auto seen = [&] { return rig.modulation.mappings_to(level).at(0); };
    CHECK(seen().tag == "L1");
    CHECK(seen().name == rig.modulation.name_of(lfo));
    CHECK(seen().strength == ModulationAmount::default_strength);
    CHECK_FALSE(seen().inverted);

    REQUIRE(rig.modulation.invert(seen().id).empty());
    CHECK(seen().strength == -ModulationAmount::default_strength);
    CHECK(seen().inverted);
    CHECK(rig.session.history().undo_name() == "Invert Mapping");
    REQUIRE(rig.modulation.invert(seen().id).empty());
    CHECK_FALSE(seen().inverted);
    // Of a Range the ends change places.
    rig.session.project().set_amount_range(seen().id, -2.0, 3.0);
    REQUIRE(rig.modulation.invert(seen().id).empty());
    CHECK(rig.amounts()[0].minimum == 3.0);
    CHECK(rig.amounts()[0].maximum == -2.0);
    CHECK(seen().inverted);
    CHECK_FALSE(rig.modulation.invert(evenflow::engine::AmountId{999}).empty());
}

TEST_CASE("The limit of CV is the Project's, and set as one undo step", "[app][TOOL-42]")
{
    Rig rig;
    CHECK(rig.modulation.cv_limit() == 10.0);
    REQUIRE(rig.modulation.set_cv_limit(24.0).empty());
    CHECK(rig.session.project().cv_limit() == 24.0);
    CHECK(rig.session.history().undo_name() == "Change Limit of CV");
    CHECK_FALSE(rig.modulation.set_cv_limit(1000.0).empty());
    REQUIRE(rig.session.editor().undo());
    CHECK(rig.modulation.cv_limit() == 10.0);
}

TEST_CASE("Clicking a setting of Evenflow's own effect maps an Offset to it",
          "[app][MOD-10][FX-2]")
{
    Rig rig;
    using evenflow::engine::EffectDevice;
    using evenflow::engine::EffectKind;
    using evenflow::engine::EffectSettingDestination;
    using evenflow::engine::UtilitySetting;
    evenflow::engine::Project& project = rig.session.project();
    const auto bass = project.add_device(rig.id(rig.second), EffectDevice::of(EffectKind::utility));
    const auto main =
        project.add_device(evenflow::engine::main_track, EffectDevice::of(EffectKind::utility));
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;

    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_effect_setting(bass, UtilitySetting::gain).empty());
    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_effect_setting(main, UtilitySetting::phase_left).empty());

    auto amounts = rig.modulation.view().amounts;
    REQUIRE(amounts.size() == 2);
    CHECK(amounts[0].destination == "Bass: Gain (Utility)");
    CHECK(amounts[1].destination == "Main: Phase Left (Utility)");
    // A switch moves only over its whole travel.
    CHECK(rig.amounts()[0].strength == ModulationAmount::default_strength);
    CHECK(rig.amounts()[1].strength == 1.0);

    // A Range mapping of a level is set in dB, down to silence.
    const auto range = evenflow::engine::ModulationMode::range;
    REQUIRE(rig.modulation.set_mode(amounts[0].id, range).empty());
    amounts = rig.modulation.view().amounts;
    CHECK(amounts[0].minimum_control.unit == "dB");
    CHECK(amounts[0].minimum_control.max == 24.0);
    REQUIRE(rig.modulation.set_minimum(amounts[0].id, -12.0).empty());
    CHECK(rig.modulation.view().amounts[0].minimum == -12.0);

    project.remove_device(rig.id(rig.second), bass);
    rig.modulation.start_mapping(lfo);
    CHECK_FALSE(rig.modulation.click_effect_setting(bass, UtilitySetting::gain).empty());
}

TEST_CASE("The panel changes an Amount's strength, a drag at a time", "[app][UI-5][MOD-2]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    rig.modulation.start_mapping(of_kind<engine::Lfo>(rig.modulation.view()).at(0).id);
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());
    const auto amount = rig.amounts().at(0).id;

    const auto spec = ModulationModel::strength_control();
    CHECK(spec.min == -100.0);
    CHECK(spec.max == 100.0);
    CHECK(spec.unit == "%");
    CHECK(ModulationModel::strength_from_control(-40.0) == Approx(-0.4));
    CHECK(ModulationModel::control_from_strength(0.25) == Approx(25.0));

    const Gesture drag = Gesture::start();
    REQUIRE(rig.modulation.set_strength(amount, 0.4, drag).empty());
    rig.now += std::chrono::milliseconds(10);
    REQUIRE(rig.modulation.set_strength(amount, -0.6, drag).empty());
    CHECK(rig.amounts().at(0).strength == Approx(-0.6));
    CHECK(rig.modulation.view().amounts.at(0).strength == Approx(-0.6));
    CHECK(rig.session.history().undo_name() == "Change Modulation Strength");

    // Beyond the range is clamped; what is not a number is refused.
    REQUIRE(rig.modulation.set_strength(amount, 3.0).empty());
    CHECK(rig.amounts().at(0).strength == 1.0);
    CHECK_FALSE(rig.modulation.set_strength(amount, std::nan("")).empty());

    // The drag is one undo step, back to where it started.
    REQUIRE(rig.session.undo());
    CHECK(rig.amounts().at(0).strength == Approx(-0.6));
    REQUIRE(rig.session.undo());
    CHECK(rig.amounts().at(0).strength == Approx(0.25));
    REQUIRE(rig.session.redo());
    CHECK(rig.amounts().at(0).strength == Approx(-0.6));

    // The held-back hand-over happens on a later poll (no throw either way).
    rig.now += ModulationModel::drag_interval;
    rig.session.editor().poll();
}

TEST_CASE("The panel removes an Amount, and undo brings it back", "[app][UI-5][PRJ-30]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());
    const auto amount = rig.amounts().at(0).id;

    REQUIRE(rig.modulation.remove_amount(amount).empty());
    CHECK(rig.amounts().empty());
    CHECK(rig.modulation.view().amounts.empty());
    CHECK(rig.session.history().undo_name() == "Remove Modulation");
    CHECK_FALSE(rig.modulation.remove_amount(amount).empty());

    REQUIRE(rig.session.undo());
    REQUIRE(rig.amounts().size() == 1);
    CHECK(rig.amounts()[0].id == amount);
    CHECK(rig.modulation.view().amounts.size() == 1);

    // Removing the LFO removes its Amounts too, as one step.
    REQUIRE(rig.modulation.remove_modulator(rig.target(rig.first), lfo).empty());
    CHECK(rig.amounts().empty());
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).empty());
    CHECK(rig.session.history().undo_name() == "Remove LFO");
    REQUIRE(rig.session.undo());
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).size() == 1);
    CHECK(rig.amounts().size() == 1);
    REQUIRE(rig.session.redo());
    CHECK(rig.amounts().empty());
}

TEST_CASE("An LFO's rate can be changed", "[app][LFO-1][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    const auto spec = ModulationModel::rate_control();
    CHECK(spec.unit == "Hz");
    CHECK(spec.default_value == 1.0);

    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 4.5).empty());
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).at(0).settings().rate_hz == 4.5);
    CHECK(rig.session.history().undo_name() == "Change LFO Rate");
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 1e6).empty());
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).at(0).settings().rate_hz == 400.0);
    CHECK_FALSE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, std::nan("")).empty());
}

TEST_CASE("An LFO goes by its rate, on either range, or by its cycle", "[app][LFO-3][UI-5]")
{
    Rig rig;
    const auto target = rig.target(rig.first);
    REQUIRE(rig.modulation.add_module(target, engine::Lfo{}).empty());
    const auto shown =
        [&rig] { return of_kind<engine::Lfo>(rig.modulation.view()).at(0).settings(); };
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;

    // A new one by its cycle; each brings the LFO over.
    CHECK(shown().synced);
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 3.0).empty());
    CHECK_FALSE(shown().synced);
    const LfoCycle eighths{.bars = 0, .note = 8, .feel = NoteFeel::triplet};
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::cycle, place_of(eighths)).empty());
    CHECK(shown().synced);
    CHECK(shown().cycle == eighths);
    CHECK(rig.session.history().undo_name() == "Change LFO Rate");
    CHECK(shown().cycle == eighths);
    // Each is kept while the other is used.
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::synced, 0.0).empty());
    CHECK(shown().rate_hz == 3.0);
    CHECK(rig.session.history().undo_name() == "Unsync LFO");
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::synced, 1.0).empty());
    CHECK(shown().cycle == eighths);
    CHECK(rig.session.history().undo_name() == "Sync LFO");
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::synced, 0.0).empty());

    // The x10 range.
    const auto wide = ModulationModel::rate_control(true);
    CHECK(wide.min == Approx(0.1));
    CHECK(wide.max == Approx(400.0));
    REQUIRE(rig.modulation.set_lfo_times_ten(target, lfo, true).empty());
    CHECK(shown().rate_hz == Approx(30.0));
    CHECK(shown().on_times_ten());
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 1000.0).empty());
    CHECK(shown().rate_hz == 400.0);
    REQUIRE(rig.modulation.set_lfo_times_ten(target, lfo, false).empty());
    CHECK(shown().rate_hz == Approx(40.0));
    CHECK_FALSE(shown().on_times_ten());
    CHECK(rig.session.history().undo_name() == "Change LFO Rate Range");
}

TEST_CASE("A free LFO is retriggered, and a synced one is not", "[app][LFO-8][UI-5]")
{
    Rig rig;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
    MixerModel& mixer = rig.session.mixer();
    OfflineRenderer renderer(rig.engine, stereo);
    (void)rig.map_volume(rig.first);
    const auto target = rig.target(rig.first);
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    CHECK_FALSE(rig.modulation.retrigger_lfo(target, lfo).empty());

    rig.now += ModulationModel::drag_interval;
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 1.0).empty());
    (void)renderer.render(64);
    const double start = mixer.strip(rig.first).volume_modulation.now.value();
    (void)renderer.render(9600);
    CHECK(mixer.strip(rig.first).volume_modulation.now.value() > start + 1.0);
    const std::string last_edit = rig.session.history().undo_name();
    REQUIRE(rig.modulation.retrigger_lfo(target, lfo).empty());
    (void)renderer.render(64);
    CHECK(mixer.strip(rig.first).volume_modulation.now.value() == Approx(start).margin(1e-6));
    CHECK(rig.session.history().undo_name() == last_edit);

    REQUIRE(rig.modulation.remove_modulator(target, lfo).empty());
    CHECK_FALSE(rig.modulation.retrigger_lfo(target, lfo).empty());
}

namespace {

std::string set_waveform(Rig& rig, engine::ModulatorId lfo, LfoWaveform waveform)
{
    return rig.modulation.set_setting(lfo, LfoSetting::waveform, static_cast<double>(waveform));
}

} // namespace

TEST_CASE("An LFO's settings can be changed",
          "[app][LFO-2][LFO-4][LFO-5][LFO-6][LFO-9][UI-5]")
{
    Rig rig;
    const auto target = rig.target(rig.first);
    REQUIRE(rig.modulation.add_module(target, engine::Lfo{}).empty());
    const auto shown =
        [&rig] { return of_kind<engine::Lfo>(rig.modulation.view()).at(0).settings(); };
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    CHECK(shown().shape == 0.0);
    CHECK(shown().steps == 0);

    REQUIRE(set_waveform(rig, lfo, LfoWaveform::triangle).empty());
    CHECK(shown().waveform == LfoWaveform::triangle);
    CHECK(rig.session.history().undo_name() == "Change LFO Waveform");
    REQUIRE(rig.modulation.set_setting(lfo, LfoSetting::shape, -0.5).empty());
    CHECK(shown().shape == -0.5);
    CHECK(rig.session.history().undo_name() == "Change LFO Shape");
    REQUIRE(rig.modulation.set_setting(lfo, LfoSetting::steps, 7.0).empty());
    CHECK(shown().steps == 8);
    CHECK(rig.session.history().undo_name() == "Change LFO Steps");

    for (const std::size_t setting :
         {LfoSetting::jitter, LfoSetting::smooth, engine::ModulatorSetting::level,
          engine::ModulatorSetting::bias, LfoSetting::phase}) {
        const double value = setting == LfoSetting::phase ? 25.0 : 0.25;
        REQUIRE(rig.modulation.set_setting(lfo, setting, value).empty());
        const auto now = rig.modulation.setting(*rig.modulation.modulator(lfo), setting).shown;
        CHECK(now.value == value);
        CHECK(rig.session.history().undo_name() == "Change LFO " + now.name);
    }
    CHECK(shown().jitter == 0.25);
    CHECK(shown().smooth == 0.25);
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).at(0).modulator.level == 0.25);
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).at(0).modulator.bias == 0.25);
    CHECK(shown().phase_degrees == 25.0);
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::hold, 1.0).empty());
    CHECK(shown().hold);
    CHECK(rig.session.history().undo_name() == "Hold LFO");
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::hold, 0.0).empty());
    CHECK_FALSE(shown().hold);
    CHECK(rig.session.history().undo_name() == "Release LFO");

    // Held to what there is.
    REQUIRE(rig.modulation.set_setting(lfo, LfoSetting::shape, 7.0).empty());
    CHECK(shown().shape == 1.0);
    CHECK_FALSE(rig.modulation.set_setting(lfo, LfoSetting::shape, std::nan("")).empty());
    REQUIRE(rig.modulation.set_setting(lfo, LfoSetting::steps, 100.0).empty());
    CHECK(shown().steps == 24);
    REQUIRE(rig.modulation.set_setting(lfo, LfoSetting::steps, 0.0).empty());
    CHECK(shown().steps == 0);

    // What is set already is no step of the history.
    REQUIRE(set_waveform(rig, lfo, LfoWaveform::triangle).empty());
    CHECK(rig.session.history().undo_name() == "Change LFO Steps");

    REQUIRE(rig.modulation.remove_modulator(target, lfo).empty());
    CHECK_FALSE(set_waveform(rig, lfo, LfoWaveform::sine).empty());
    CHECK_FALSE(rig.modulation.set_setting(lfo, LfoSetting::shape, 0.0).empty());
    CHECK_FALSE(rig.modulation.set_setting(lfo, LfoSetting::steps, 0.0).empty());
}

TEST_CASE("An LFO keeps the shape and steps that its waveform does not take",
          "[app][LFO-4][UI-5]")
{
    Rig rig;
    const auto target = rig.target(rig.first);
    REQUIRE(rig.modulation.add_module(target, engine::Lfo{}).empty());
    const auto shown =
        [&rig] { return of_kind<engine::Lfo>(rig.modulation.view()).at(0).settings(); };
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    CHECK(takes_shape(shown().waveform));
    CHECK(takes_steps(shown().waveform));
    REQUIRE(rig.modulation.set_setting(lfo, LfoSetting::shape, 0.5).empty());
    REQUIRE(rig.modulation.set_setting(lfo, LfoSetting::steps, 3.0).empty());

    REQUIRE(set_waveform(rig, lfo, LfoWaveform::square).empty());
    CHECK(takes_shape(shown().waveform));
    CHECK_FALSE(takes_steps(shown().waveform));
    CHECK(rig.modulation.set_setting(lfo, LfoSetting::shape, 0.25).empty());

    REQUIRE(set_waveform(rig, lfo, LfoWaveform::random).empty());
    CHECK_FALSE(takes_shape(shown().waveform));
    CHECK_FALSE(takes_steps(shown().waveform));

    // They are there again with a waveform that takes them.
    REQUIRE(set_waveform(rig, lfo, LfoWaveform::ramp_up).empty());
    CHECK(shown().shape == 0.25);
    CHECK(shown().steps == 4);
}

TEST_CASE("The LFO's controls go by their conventions", "[app][LFO-4][LFO-5][LFO-6][UI-21]")
{
    Rig rig;
    const engine::Modulator lfo{.kind = engine::Lfo{}};
    const auto control = [&](std::size_t setting) {
        return ControlModel(rig.modulation.setting(lfo, setting).shown.control);
    };
    for (const std::size_t setting : {LfoSetting::shape, engine::ModulatorSetting::bias}) {
        CHECK(control(setting).display(-1.0) == "-100%");
        CHECK(control(setting).display(control(setting).spec().max) == "100%");
        CHECK(control(setting).display() == "0%");
    }
    for (const std::size_t setting :
         {LfoSetting::jitter, LfoSetting::smooth, engine::ModulatorSetting::level}) {
        CHECK(control(setting).spec().min == 0.0);
        CHECK(control(setting).spec().max == 1.0);
    }
    CHECK(control(LfoSetting::smooth).display() == "0%");
    CHECK(control(engine::ModulatorSetting::level).display() == "100%");

    ControlModel phase = control(LfoSetting::phase);
    CHECK(phase.display() == "0\u00b0");
    CHECK(phase.spec().max == 360.0);
    CHECK(phase.set_text("90\u00b0"));
    CHECK(phase.value() == 90.0);

    const std::vector<std::string> steps =
        rig.modulation.setting(lfo, LfoSetting::steps).shown.choices;
    CHECK(steps.front() == "Off");
    CHECK(steps.at(1) == "2");
    CHECK(steps.back() == "24");

    CHECK(ModulationModel::waveform_name(LfoWaveform::ramp_up) == "Ramp up");
}

TEST_CASE("A drag of an LFO's rate reaches the engine only now and then", "[app][LFO-1][UI-5]")
{
    Rig rig;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
    MixerModel& mixer = rig.session.mixer();
    OfflineRenderer renderer(rig.engine, stereo);
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());
    // How far the volume the LFO moves goes in a moment, in dB.
    const auto movement = [&] {
        (void)renderer.render(64);
        const double before = mixer.strip(rig.first).volume_modulation.now.value();
        (void)renderer.render(2400);
        return std::abs(mixer.strip(rig.first).volume_modulation.now.value() - before);
    };

    // The first move of the drag is heard at once: an LFO that hardly moves.
    const Gesture drag = Gesture::start();
    rig.now += ModulationModel::drag_interval;
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 0.01, drag).empty());
    const double slow = movement();
    CHECK(slow < 0.1);
    // The moves just after are in the Project but held back from the engine...
    rig.now += ModulationModel::drag_interval / 2;
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 5.0, drag).empty());
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).at(0).settings().rate_hz == 5.0);
    rig.session.editor().poll();
    CHECK(movement() < 0.1);
    // ...until the interval is over, and the last of them is never lost.
    rig.now += ModulationModel::drag_interval;
    rig.session.editor().poll();
    CHECK(movement() > 0.5);
    // The drag is one undo step.
    REQUIRE(rig.session.undo());
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).at(0).settings().rate_hz == 1.0);
}

TEST_CASE("Edits to a track that is gone say so", "[app][UI-5]")
{
    Rig rig;
    const auto stale = rig.target(rig.second);
    rig.session.grid().remove_track(rig.second);
    CHECK_FALSE(rig.modulation.add_module(stale, engine::Lfo{}).empty());
    for (const auto& track : rig.session.project().tracks()) {
        CHECK(track.modulators.empty());
    }
    CHECK(rig.session.history().undo_name() != "Add LFO");
}

TEST_CASE("A modulated volume is marked and shows its value moving", "[app][MOD-6][MIX-1]")
{
    Rig rig;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
    MixerModel& mixer = rig.session.mixer();
    OfflineRenderer renderer(rig.engine, stereo);
    mixer.set_volume_db(rig.first, -6.0);

    CHECK_FALSE(mixer.strip(rig.first).volume_modulation.modulated);
    CHECK_FALSE(mixer.strip(rig.first).volume_modulation.now);

    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    REQUIRE(rig.modulation.set_setting(of_kind<engine::Lfo>(rig.modulation.view()).at(0).id, engine::LfoSetting::rate, 2.0)
                .empty());
    rig.modulation.start_mapping(of_kind<engine::Lfo>(rig.modulation.view()).at(0).id);
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());

    auto strip = mixer.strip(rig.first);
    CHECK(strip.volume_modulation.modulated);
    CHECK(strip.volume_db == -6.0); // the Base Value, which the fader sets
    CHECK_FALSE(mixer.strip(rig.second).volume_modulation.modulated);

    // The engine's value is polled: it moves from block to block.
    (void)renderer.render(3200);
    const auto before = mixer.strip(rig.first).volume_modulation.now;
    (void)renderer.render(3200);
    const auto after = mixer.strip(rig.first).volume_modulation.now;
    REQUIRE(before);
    REQUIRE(after);
    CHECK(*before != *after);
    CHECK(*after > -6.0 - 40.0);
    CHECK(*after < 6.0);

    // Removing the mapping takes the mark away.
    REQUIRE(rig.modulation.remove_amount(rig.amounts().at(0).id).empty());
    CHECK_FALSE(mixer.strip(rig.first).volume_modulation.modulated);
}

TEST_CASE("A mapping switches to a Range mapping that covers what it covered, and back",
          "[app][MOD-3][MOD-10][UI-5]")
{
    Rig rig;
    rig.session.mixer().set_volume_db(rig.first, -12.0);
    const auto amount = rig.map_volume(rig.first);
    // Upside down: the LFO's highest gives the quietest.
    REQUIRE(rig.modulation.set_strength(amount, -0.2).empty());

    REQUIRE(rig.modulation.set_mode(amount, ModulationMode::range).empty());
    const double middle = evenflow::engine::volume_travel(-12.0);
    CHECK(evenflow::engine::volume_travel(rig.amounts()[0].minimum) == Approx(middle + 0.2));
    CHECK(evenflow::engine::volume_travel(rig.amounts()[0].maximum) == Approx(middle - 0.2));
    auto shown = rig.modulation.view().amounts.at(0);
    CHECK(shown.mode == ModulationMode::range);
    CHECK(shown.minimum == rig.amounts()[0].minimum); // in dB
    CHECK(shown.minimum_control.unit == "dB");
    CHECK(shown.minimum_control.default_value == MixerModel::volume_floor_db);
    CHECK(shown.maximum_control.default_value == 6.0);

    // Its ends, as the control has them: the bottom is silence.
    REQUIRE(rig.modulation.set_minimum(amount, MixerModel::volume_floor_db).empty());
    REQUIRE(rig.modulation.set_maximum(amount, 100.0).empty());
    CHECK(rig.amounts()[0].minimum == -std::numeric_limits<double>::infinity());
    CHECK(rig.amounts()[0].maximum == 6.0);
    CHECK(rig.modulation.view().amounts.at(0).minimum == MixerModel::volume_floor_db);
    CHECK_FALSE(rig.modulation.set_minimum(amount, std::nan("")).empty());
    CHECK_FALSE(rig.modulation.set_strength(amount, 0.5).empty()); // it has none
    CHECK(rig.amounts()[0].mode == ModulationMode::range);

    // The whole of the fader's travel is half of it either way.
    REQUIRE(rig.modulation.set_mode(amount, ModulationMode::offset).empty());
    CHECK(rig.modulation.view().amounts.at(0).strength == Approx(0.5));
    CHECK_FALSE(rig.modulation.set_minimum(amount, 0.0).empty());
    CHECK_FALSE(rig.modulation.set_maximum(amount, 0.0).empty());

    // Each is a step of the undo history.
    REQUIRE(rig.session.undo());
    CHECK(rig.amounts()[0].maximum == 6.0);
    REQUIRE(rig.session.undo());
    REQUIRE(rig.session.undo());
    CHECK(rig.modulation.view().amounts.at(0).maximum == Approx(shown.maximum));
    REQUIRE(rig.session.undo());
    CHECK(rig.amounts()[0].strength == -0.2);

    // What an Offset reached beyond the travel is left out.
    REQUIRE(rig.modulation.set_strength(amount, 1.0).empty());
    REQUIRE(rig.modulation.set_mode(amount, ModulationMode::range).empty());
    CHECK(rig.modulation.view().amounts.at(0).minimum == MixerModel::volume_floor_db);
    CHECK(rig.modulation.view().amounts.at(0).maximum == Approx(6.0));
    CHECK_FALSE(rig.modulation.set_mode({}, ModulationMode::offset).empty());
}

TEST_CASE("The panel bends a mapping and makes it go one way", "[app][MOD-4][MOD-16][UI-5]")
{
    Rig rig;
    const auto amount = rig.map_volume(rig.first);
    const auto spec = ModulationModel::curve_control();
    CHECK(spec.min == -100.0);
    CHECK(spec.max == 100.0);
    CHECK(spec.default_value == 0.0);

    const Gesture drag = Gesture::start();
    REQUIRE(rig.modulation.set_curve(amount, 0.2, drag).empty());
    REQUIRE(rig.modulation.set_curve(amount, -0.5, drag).empty());
    CHECK(rig.amounts()[0].curve == -0.5);
    CHECK(rig.modulation.view().amounts.at(0).curve == -0.5);
    CHECK(rig.session.history().undo_name() == "Change Modulation Curve");
    REQUIRE(rig.session.undo()); // the drag is one step
    CHECK(rig.amounts()[0].curve == 0.0);
    REQUIRE(rig.modulation.set_curve(amount, 7.0).empty());
    CHECK(rig.amounts()[0].curve == 1.0);
    CHECK_FALSE(rig.modulation.set_curve(amount, std::nan("")).empty());
    CHECK_FALSE(rig.modulation.set_curve({}, 0.5).empty());

    REQUIRE(rig.modulation.set_unipolar(amount, true).empty());
    CHECK(rig.modulation.view().amounts.at(0).unipolar);
    CHECK(rig.session.history().undo_name() == "Make Mapping Unipolar");
    CHECK_FALSE(rig.modulation.set_unipolar({}, true).empty());
    REQUIRE(rig.session.undo());
    CHECK_FALSE(rig.modulation.view().amounts.at(0).unipolar);
}

TEST_CASE("A unipolar mapping covers one side of the control as a Range mapping, and back",
          "[app][MOD-10][MOD-16][UI-5]")
{
    Rig rig;
    rig.session.mixer().set_volume_db(rig.first, -12.0);
    const auto amount = rig.map_volume(rig.first);
    REQUIRE(rig.modulation.set_strength(amount, 0.3).empty());
    REQUIRE(rig.modulation.set_unipolar(amount, true).empty());
    REQUIRE(rig.modulation.set_curve(amount, 0.5).empty());

    REQUIRE(rig.modulation.set_mode(amount, ModulationMode::range).empty());
    CHECK(rig.amounts()[0].minimum == Approx(-12.0));
    CHECK(evenflow::engine::volume_travel(rig.amounts()[0].maximum)
          == Approx(evenflow::engine::volume_travel(-12.0) + 0.3));
    CHECK(rig.modulation.view().amounts.at(0).curve == 0.5);
    CHECK_FALSE(rig.modulation.set_unipolar(amount, false).empty()); // it goes one way as it is

    REQUIRE(rig.modulation.set_mode(amount, ModulationMode::offset).empty());
    CHECK(rig.amounts()[0].strength == Approx(0.3));
    CHECK(rig.amounts()[0].unipolar);
    CHECK(rig.amounts()[0].curve == 0.5);
}

TEST_CASE("A Source is mapped straight to a Destination, and the mapping taken to another",
          "[app][UI-94][UI-96][PRJ-30]")
{
    using evenflow::engine::TrackPanDestination;
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const ModulationSource selected = *rig.modulation.view().selected;
    const ModulationDestination volume = TrackVolumeDestination{rig.id(rig.second)};
    const ModulationDestination pan = TrackPanDestination{rig.id(rig.second)};

    REQUIRE(rig.modulation.map(lfo, volume).empty());
    CHECK(rig.modulation.view().selected == selected);
    CHECK_FALSE(rig.modulation.mapping());
    auto cables = rig.modulation.cables();
    std::erase_if(cables, [&](const auto& cable) { // those that start the LFOs
        return rig.session.project().is_gate(cable.destination);
    });
    REQUIRE(cables.size() == 1);
    CHECK(cables[0].tag == "L1");
    CHECK(cables[0].source == ModulationSource{lfo});
    CHECK(cables[0].destination == volume);

    const auto amount = cables[0].amount;
    REQUIRE(rig.modulation.set_strength(amount, -0.75).empty());
    REQUIRE(rig.modulation.move_amount(amount, pan).empty());
    CHECK(rig.session.history().undo_name() == "Move Mapping");
    CHECK(rig.amounts().at(0).destination == pan);
    CHECK(rig.amounts().at(0).strength == -0.75);
    REQUIRE(rig.session.undo());
    CHECK(rig.amounts().at(0).destination == volume);

    // A Range over the lower half of the fader's way is one over the left half of the pan's.
    REQUIRE(rig.modulation.set_mode(amount, ModulationMode::range).empty());
    REQUIRE(rig.modulation.set_minimum(amount, -1000.0).empty()); // silence
    REQUIRE(rig.modulation.set_maximum(amount, evenflow::engine::volume_db_at(0.5)).empty());
    REQUIRE(rig.modulation.move_amount(amount, pan).empty());
    CHECK(rig.amounts().at(0).minimum == Approx(-1.0));
    CHECK(rig.amounts().at(0).maximum == Approx(0.0).margin(0.02));

    // What cannot be mapped cannot be moved there either.
    const evenflow::engine::AmountDestination own{amount}; // a Range has no strength
    CHECK_FALSE(rig.modulation.refusal(lfo, own).empty());
    CHECK_FALSE(rig.modulation.map(lfo, own).empty());
    CHECK_FALSE(rig.modulation.move_amount(amount, own).empty());
    CHECK(rig.amounts().size() == 1);
}

TEST_CASE("A second Range mapping on one parameter is refused", "[app][MOD-5][UI-5]")
{
    Rig rig;
    const auto first = rig.map_volume(rig.first);
    const auto second = rig.map_volume(rig.first);
    const auto elsewhere = rig.map_volume(rig.second);
    REQUIRE(rig.modulation.set_mode(first, ModulationMode::range).empty());
    CHECK(rig.modulation.set_mode(second, ModulationMode::range)
          == "That parameter has a Range mapping already.");
    CHECK(rig.amounts()[1].mode == ModulationMode::offset);
    CHECK(rig.modulation.set_mode(elsewhere, ModulationMode::range).empty());

    REQUIRE(rig.modulation.remove_amount(first).empty());
    CHECK(rig.modulation.set_mode(second, ModulationMode::range).empty());
}

TEST_CASE("A Range mapping of a CV level is in volts, across the output's span",
          "[app][MOD-3][MOD-10][CV-20]")
{
    Rig rig;
    std::string asked;
    const auto span = [&asked](const std::optional<std::string>& output) {
        asked = output.value_or("");
        return 5.0;
    };
    ModulationModel modulation{rig.session, rig.engine, span};
    auto& project = rig.session.project();
    const auto device = project.add_device(
        rig.id(rig.first), evenflow::engine::CvLevelDevice{.output = "Mod", .level_volts = 1.0});
    REQUIRE(modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    modulation.start_mapping(*modulation.view().selected);
    REQUIRE(modulation.click_cv_level(device).empty());
    const auto amount = rig.amounts()[0].id;
    REQUIRE(modulation.set_strength(amount, 0.2).empty()); // 2 V either way
    REQUIRE(modulation.set_mode(amount, ModulationMode::range).empty());
    CHECK(asked == "Mod");
    const auto shown = modulation.view().amounts.at(0);
    CHECK(shown.minimum == Approx(-1.0));
    CHECK(shown.maximum == Approx(3.0));
    CHECK(shown.maximum_control.max == 5.0);
    CHECK(shown.maximum_control.unit == "V");
    REQUIRE(modulation.set_maximum(amount, 9.0).empty());
    CHECK(rig.amounts()[0].maximum == 5.0);
    REQUIRE(modulation.set_mode(amount, ModulationMode::offset).empty());
    CHECK(rig.amounts()[0].strength == Approx(0.3));
}

TEST_CASE("Feedback above 100 % that a Range sets is turned down at once, and given back",
          "[app][MOD-24][MOD-25][PRJ-30]")
{
    using evenflow::engine::DelaySetting;
    Rig rig;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
    OfflineRenderer renderer(rig.engine, stereo);
    const auto track = rig.id(rig.first);
    const PluginCatalog catalog;
    ChainModel chain(rig.session, rig.engine, catalog);
    const ChainModel::Target target{rig.session.generation(), track};
    REQUIRE(chain.add_effect(target, evenflow::engine::EffectKind::delay).empty());
    const auto device = chain.view().effects.at(0).id;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    rig.modulation.start_mapping(*rig.modulation.view().selected);
    REQUIRE(rig.modulation.click_effect_setting(device, DelaySetting::feedback).empty());
    const auto amount = rig.amounts().back().id;
    REQUIRE(rig.modulation.set_mode(amount, ModulationMode::range).empty());
    REQUIRE(rig.modulation.set_minimum(amount, 110.0).empty());
    REQUIRE(rig.modulation.set_maximum(amount, 110.0).empty());
    rig.now += ModulationModel::drag_interval;
    rig.session.editor().poll();
    (void)renderer.render(4800);
    const auto feedback = [&] {
        return chain.view().effects.at(0).settings.at(DelaySetting::feedback);
    };
    const auto in_project = [&] {
        return rig.session.project().track(track).device<evenflow::engine::EffectDevice>(device)->values[DelaySetting::feedback];
    };
    const double before = in_project();
    CHECK(feedback().value == Approx(110.0)); // where it is, not where the Project has it
    const auto step = rig.session.history().undo_name();

    REQUIRE(chain.set_effect_setting(target, device, DelaySetting::feedback, 40.0).empty());
    CHECK(feedback().value == Approx(40.0));
    (void)renderer.render(4800);
    CHECK(feedback().modulation.now.value() == Approx(40.0));
    // Stopping, and an edit elsewhere, leave it held; and undo knows nothing of it.
    (void)rig.engine.transport().stop();
    CHECK(rig.session.history().undo_name() == step);
    REQUIRE(rig.session.mixer().set_volume_db(rig.second, -3.0).empty());
    (void)renderer.render(4800);
    CHECK(feedback().modulation.now.value() == Approx(40.0));

    rig.modulation.release_all();
    CHECK_FALSE(rig.modulation.holds_any());
    (void)renderer.render(4800); // 100 ms
    CHECK(feedback().modulation.now.value() == Approx(110.0));

    // It ends with its mapping, and with the Project.
    REQUIRE(chain.set_effect_setting(target, device, DelaySetting::feedback, 40.0).empty());
    REQUIRE(rig.modulation.remove_amount(amount).empty());
    CHECK_FALSE(rig.modulation.holds_any());
    CHECK(in_project() == before);
    REQUIRE(rig.session.undo());
    CHECK_FALSE(rig.modulation.holds_any());
    REQUIRE(chain.set_effect_setting(target, device, DelaySetting::feedback, 40.0).empty());
    CHECK(rig.modulation.holds_any());
    rig.session.save_as(rig.scratch.path() / "Song");
    CHECK(rig.modulation.holds_any());
    CHECK(rig.session.project().track(track).device<evenflow::engine::EffectDevice>(device)->values[DelaySetting::feedback]
          == before);
    rig.session.open(rig.scratch.path() / "Song");
    CHECK_FALSE(rig.modulation.holds_any());
}

TEST_CASE("A volume with a Range mapping is shown as driven, and moving it takes it over",
          "[app][MOD-5][MOD-6][MOD-24][MOD-25][MIX-1]")
{
    Rig rig;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
    MixerModel& mixer = rig.session.mixer();
    OfflineRenderer renderer(rig.engine, stereo);
    mixer.set_volume_db(rig.first, -6.0);
    const auto amount = rig.map_volume(rig.first);
    CHECK_FALSE(mixer.strip(rig.first).volume_modulation.driven);
    REQUIRE(rig.modulation.set_mode(amount, ModulationMode::range).empty());
    REQUIRE(rig.modulation.set_minimum(amount, -20.0).empty());
    REQUIRE(rig.modulation.set_maximum(amount, -20.0).empty());

    CHECK(mixer.strip(rig.first).volume_modulation.driven);
    CHECK_FALSE(mixer.strip(rig.first).volume_modulation.modulated); // the two marks are apart
    CHECK(mixer.set_volume_db(rig.first, 0.0).empty());
    CHECK(mixer.strip(rig.first).volume_modulation.held);
    CHECK(mixer.strip(rig.first).volume_modulation.shown(-6.0) == 0.0);
    CHECK(rig.modulation.holds_any());
    // No edit of the Project, and no undo step.
    CHECK(mixer.strip(rig.first).volume_db == -6.0);
    CHECK(rig.session.history().undo_name() == "Change Mapping Range");
    CHECK(mixer.set_volume_db(rig.second, 0.0).empty()); // the others move
    CHECK(mixer.strip(rig.second).volume_db == 0.0);
    rig.now += ModulationModel::drag_interval;
    rig.session.editor().poll();
    (void)renderer.render(4800);
    CHECK(mixer.strip(rig.first).volume_modulation.now.value() == Approx(0.0).margin(1e-9));
    rig.modulation.release(TrackVolumeDestination{rig.id(rig.first)});
    (void)renderer.render(4800);
    CHECK(mixer.strip(rig.first).volume_modulation.now.value() == Approx(-20.0));

    // The LFO may be mapped to it a second time, as an Offset.
    (void)rig.map_volume(rig.first);
    CHECK(mixer.strip(rig.first).volume_modulation.driven);
    CHECK(mixer.strip(rig.first).volume_modulation.modulated);

    REQUIRE(rig.modulation.remove_amount(amount).empty());
    mixer.set_volume_db(rig.first, 0.0);
    CHECK(mixer.strip(rig.first).volume_db == 0.0);
}

TEST_CASE("An LFO is mapped to a track's pan and to its mute", "[app][MIX-6][MOD-10][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;

    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_track_pan(rig.id(rig.first)).empty());
    CHECK_FALSE(rig.modulation.mapping());
    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_track_mute(rig.id(rig.second)).empty());

    auto shown = rig.modulation.view().amounts;
    REQUIRE(shown.size() == 2);
    CHECK(shown[0].destination == "Drums: Pan");
    CHECK(shown[0].strength == ModulationAmount::default_strength);
    CHECK(shown[1].destination == "Bass: Mute");
    // A weaker one would hardly ever mute it.
    CHECK(shown[1].strength == ModulationAmount::max_strength);

    // As Range mappings the pan is in percent, and the mute has two values.
    const auto pan = rig.amounts()[0].id;
    const auto mute = rig.amounts()[1].id;
    REQUIRE(rig.modulation.set_mode(pan, ModulationMode::range).empty());
    REQUIRE(rig.modulation.set_mode(mute, ModulationMode::range).empty());
    shown = rig.modulation.view().amounts;
    CHECK(shown[0].minimum == Approx(-50.0));
    CHECK(shown[0].maximum == Approx(50.0));
    CHECK(shown[0].minimum_control.unit == "%");
    CHECK(shown[1].minimum == 0.0);
    CHECK(shown[1].maximum == 1.0);
    REQUIRE(rig.modulation.set_maximum(pan, 100.0).empty());
    CHECK(rig.amounts()[0].maximum == 1.0);
    REQUIRE(rig.modulation.set_minimum(mute, 0.7).empty());
    CHECK(rig.amounts()[1].minimum == 1.0);
    REQUIRE(rig.modulation.set_minimum(mute, 0.2).empty());
    CHECK(rig.amounts()[1].minimum == 0.0);

    // Back to an Offset, the mute is still moved from one to the other.
    REQUIRE(rig.modulation.set_mode(mute, ModulationMode::offset).empty());
    CHECK(rig.amounts()[1].strength == ModulationAmount::max_strength);

    rig.modulation.start_mapping(lfo);
    CHECK_FALSE(rig.modulation.click_track_pan({}).empty());
    rig.modulation.start_mapping(lfo);
    CHECK_FALSE(rig.modulation.click_track_mute({}).empty());
}

TEST_CASE("An LFO is mapped to a Send, which shows the level it has now",
          "[app][SEND-3][MOD-5][MOD-6][MOD-10]")
{
    Rig rig;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
    MixerModel& mixer = rig.session.mixer();
    const auto room = rig.session.project().add_return("Room");
    OfflineRenderer renderer(rig.engine, stereo);
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 2.0).empty());
    mixer.set_send_level(rig.first, room, -20.0);

    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_track_send(rig.id(rig.first), room).empty());
    CHECK_FALSE(rig.modulation.mapping());
    auto shown = rig.modulation.view().amounts;
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].destination == "Drums: Send to Room");
    CHECK(mixer.strip(rig.first).sends[0].modulation.modulated);
    CHECK_FALSE(mixer.strip(rig.first).sends[0].modulation.driven);

    // As a Range mapping it runs between two levels, and takes the control.
    const auto amount = rig.amounts()[0].id;
    REQUIRE(rig.modulation.set_mode(amount, ModulationMode::range).empty());
    shown = rig.modulation.view().amounts;
    CHECK(shown[0].minimum_control.max == 0.0);
    CHECK(shown[0].minimum_control.unit == "dB");
    REQUIRE(rig.modulation.set_minimum(amount, -40.0).empty());
    REQUIRE(rig.modulation.set_maximum(amount, -6.0).empty());
    rig.now += ModulationModel::drag_interval;
    rig.session.editor().poll();
    // An eighth of a second is a quarter of the cycle: the LFO is at its top.
    (void)renderer.render(6000);
    const auto send = mixer.strip(rig.first).sends[0];
    CHECK(send.modulation.driven);
    CHECK(send.modulation.now.value() == Approx(-6.0).margin(0.01));
    CHECK(mixer.set_send_level(rig.first, room, 0.0).empty());
    CHECK(mixer.strip(rig.first).sends[0].modulation.shown(-20.0) == 0.0);
    CHECK(mixer.strip(rig.first).sends[0].level_db == -20.0);

    rig.modulation.start_mapping(lfo);
    CHECK_FALSE(rig.modulation.click_track_send(rig.id(rig.first), {}).empty());
}

TEST_CASE("A modulated pan and mute show what they are now, and stay while driven",
          "[app][MIX-6][MOD-5][MOD-6]")
{
    Rig rig;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
    MixerModel& mixer = rig.session.mixer();
    OfflineRenderer renderer(rig.engine, stereo);
    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 2.0).empty());
    mixer.set_pan(rig.first, 0.5);
    auto strip = mixer.strip(rig.first);
    CHECK_FALSE(strip.pan_modulation.modulated);
    CHECK_FALSE(strip.pan_modulation.now);
    CHECK_FALSE(strip.mute_modulation.modulated);
    CHECK_FALSE(strip.mute_modulation.now);

    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_track_pan(rig.id(rig.first)).empty());
    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_track_mute(rig.id(rig.first)).empty());
    strip = mixer.strip(rig.first);
    CHECK(strip.pan_modulation.modulated);
    CHECK_FALSE(strip.pan_modulation.driven);
    CHECK(strip.mute_modulation.modulated);
    CHECK_FALSE(strip.mute_modulation.driven);
    CHECK_FALSE(strip.volume_modulation.modulated);

    // An eighth of a second is a quarter of the cycle: the LFO is at its top.
    (void)renderer.render(6000);
    strip = mixer.strip(rig.first);
    CHECK(strip.pan_modulation.now.value() == Approx(1.0));
    CHECK(strip.mute_modulation.now == 1.0);
    CHECK(strip.pan == 0.5); // the Base Values, which the controls set
    CHECK_FALSE(strip.mute);
    (void)renderer.render(12000);
    strip = mixer.strip(rig.first);
    CHECK(strip.pan_modulation.now.value() == Approx(0.0).margin(0.001));
    CHECK(strip.mute_modulation.now == 0.0);

    // Offsets leave the controls to the user, and Range mappings take them.
    mixer.set_pan(rig.first, 0.0);
    mixer.set_mute(rig.first, true);
    CHECK(mixer.strip(rig.first).pan == 0.0);
    CHECK(mixer.strip(rig.first).mute);
    REQUIRE(rig.modulation.set_mode(rig.amounts()[0].id, ModulationMode::range).empty());
    REQUIRE(rig.modulation.set_mode(rig.amounts()[1].id, ModulationMode::range).empty());
    CHECK(mixer.set_pan(rig.first, -1.0).empty());
    CHECK(mixer.set_mute(rig.first, false).empty());
    strip = mixer.strip(rig.first);
    CHECK(strip.pan == 0.0);
    CHECK(strip.mute);
    CHECK(strip.pan_modulation.driven);
    CHECK(strip.mute_modulation.driven);
    CHECK_FALSE(strip.pan_modulation.modulated);
    CHECK_FALSE(strip.mute_modulation.modulated);
    mixer.set_pan(rig.second, -1.0); // the others move
    mixer.set_mute(rig.second, true);
    CHECK(mixer.strip(rig.second).pan == -1.0);
    CHECK(mixer.strip(rig.second).mute);
}

TEST_CASE("An LFO is mapped to the strength of another's mapping", "[app][MOD-7][MOD-10][UI-5]")
{
    Rig rig;
    const auto moved = rig.map_volume(rig.second);
    const auto first = *rig.modulation.view().selected;
    REQUIRE(rig.modulation.add_module(rig.the_project(), engine::Lfo{}).empty());
    const auto other = *rig.modulation.view().selected;
    // The user picks one LFO and selects the other, to get at its mapping.
    rig.modulation.start_mapping(other);
    rig.modulation.select(first);
    CHECK(rig.modulation.mapping());
    REQUIRE(rig.modulation.click_amount(moved).empty());
    CHECK_FALSE(rig.modulation.mapping());
    CHECK(rig.session.history().undo_name() == "Map Modulation");
    REQUIRE(rig.amounts().size() == 2);
    CHECK(rig.amounts()[1].source == ModulationSource{other});
    CHECK(rig.amounts()[1].destination
          == ModulationDestination{evenflow::engine::AmountDestination{moved}});
    CHECK(rig.modulation.view().amounts.at(0).modulation.modulated);
    CHECK_FALSE(rig.modulation.view().amounts.at(0).modulation.driven);

    // An LFO may move what moves itself, and the panel says what each one does.
    const auto moving = rig.amounts()[1].id;
    rig.modulation.start_mapping(first);
    REQUIRE(rig.modulation.click_amount(moving).empty());
    auto view = rig.modulation.view();
    REQUIRE(view.amounts.size() == 2);
    CHECK(view.amounts[0].destination == "Bass: Volume");
    CHECK(view.amounts[1].destination == "Strength on a strength (Project LFO 2)");
    rig.modulation.select(other);
    view = rig.modulation.view();
    REQUIRE(view.amounts.size() == 1);
    CHECK(view.amounts[0].destination == "Strength on Bass: Volume (Drums: LFO 1)");
    CHECK(view.amounts[0].modulation.modulated);

    // Removing a mapping takes those on it along.
    REQUIRE(rig.modulation.remove_amount(moved).empty());
    CHECK(rig.amounts().empty());
    REQUIRE(rig.session.undo());
    CHECK(rig.amounts().size() == 3);
}

TEST_CASE("Only a mapping that has a strength can have it mapped", "[app][MOD-7][MOD-10]")
{
    Rig rig;
    const auto amount = rig.map_volume(rig.first);
    const auto lfo = *rig.modulation.view().selected;
    CHECK_FALSE(rig.modulation.click_amount(amount).empty()); // nothing is picked

    REQUIRE(rig.modulation.set_mode(amount, ModulationMode::range).empty());
    rig.modulation.start_mapping(lfo);
    CHECK(rig.modulation.click_amount(amount)
          == "That mapping is no Offset: it has no strength.");
    CHECK_FALSE(rig.modulation.mapping());

    REQUIRE(rig.modulation.remove_amount(amount).empty());
    rig.modulation.start_mapping(lfo);
    CHECK(rig.modulation.click_amount(amount) == "That mapping is no longer in the Project.");
    CHECK_FALSE(rig.modulation.mapping());
    CHECK(rig.amounts().empty());
}

TEST_CASE("A modulated strength shows itself moving, and one that is driven cannot be moved",
          "[app][MOD-6][MOD-5][MOD-7][UI-5]")
{
    Rig rig;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
    OfflineRenderer renderer(rig.engine, stereo);
    const auto moved = rig.map_volume(rig.first);
    const auto first = *rig.modulation.view().selected;
    const auto shown = [&] {
        rig.modulation.select(first);
        return rig.modulation.view().amounts.at(0);
    };
    CHECK_FALSE(shown().modulation.modulated);
    CHECK_FALSE(shown().modulation.now);

    REQUIRE(rig.modulation.add_module(rig.target(rig.first), engine::Lfo{}).empty());
    REQUIRE(rig.modulation.set_setting(of_kind<engine::Lfo>(rig.modulation.view()).at(1).id, engine::LfoSetting::rate, 1.0)
                .empty());
    const auto other = *rig.modulation.view().selected;
    rig.modulation.start_mapping(other);
    REQUIRE(rig.modulation.click_amount(moved).empty());
    (void)renderer.render(3200);
    const auto before = shown().modulation.now;
    (void)renderer.render(3200);
    const auto after = shown().modulation.now;
    REQUIRE(before);
    REQUIRE(after);
    CHECK(*before != *after);
    CHECK(shown().strength == ModulationAmount::default_strength);

    // As a Range mapping, in percent.
    const auto moving = rig.amounts()[1].id;
    REQUIRE(rig.modulation.set_mode(moving, ModulationMode::range).empty());
    CHECK(shown().modulation.driven);
    CHECK_FALSE(shown().modulation.modulated);
    rig.modulation.select(other);
    auto range = rig.modulation.view().amounts.at(0);
    CHECK(range.maximum_control.unit == "%");
    CHECK(range.maximum_control.max == 100.0);
    // A quarter of a range that is 200 wide, either way.
    CHECK(range.minimum == Approx(-25.0));
    CHECK(range.maximum == Approx(75.0));
    REQUIRE(rig.modulation.set_minimum(moving, -40.0).empty());
    REQUIRE(rig.modulation.set_maximum(moving, -140.0).empty());
    CHECK(rig.amounts()[1].minimum == Approx(-0.4));
    CHECK(rig.amounts()[1].maximum == -1.0);

    CHECK(rig.modulation.set_strength(moved, 0.9).empty());
    CHECK(shown().modulation.held);
    CHECK(rig.amounts()[0].strength == ModulationAmount::default_strength);
    // It has no strength while it is a Range mapping itself, so nothing moves it.
    REQUIRE(rig.modulation.set_mode(moved, ModulationMode::range).empty());
    CHECK_FALSE(shown().modulation.driven);
}

// ---- The voices of a pitch and gate device (CV-17) ------------------------------

namespace {

// With a MIDI Track "Lead" that has a pitch and gate device of two voices, and is
// the selected one.
struct VoiceRig : Rig {
    std::size_t lead = 0;
    evenflow::engine::DeviceId device{};

    VoiceRig()
    {
        lead = session.grid().add_midi_track();
        session.grid().rename_track(lead, "Lead");
        device = session.project().add_device(id(lead),
                                              PitchGateDevice{.voices = {{}, {}}});
        session.grid().select_track(lead);
    }
    [[nodiscard]] VoiceSource source(std::size_t voice, VoiceOutput output) const
    {
        return {.device = device, .voice = voice, .output = output};
    }
};

} // namespace

TEST_CASE("The voices of the selected track are listed as Sources", "[app][CV-17][UI-5]")
{
    VoiceRig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.lead), engine::Lfo{}).empty());
    auto view = rig.modulation.view();
    CHECK(of_kind<engine::Lfo>(view).size() == 1);
    REQUIRE(view.voices.size() == 6);
    CHECK(view.voices[0].name == "Voice 1 pitch");
    CHECK(view.voices[0].source == rig.source(0, VoiceOutput::pitch));
    CHECK(view.voices[4].name == "Voice 2 gate");
    CHECK(view.voices[4].source == rig.source(1, VoiceOutput::gate));
    CHECK(view.voices[5].name == "Voice 2 velocity");

    rig.modulation.select(rig.source(1, VoiceOutput::gate));
    view = rig.modulation.view();
    CHECK(view.selected == ModulationSource{rig.source(1, VoiceOutput::gate)});
    CHECK(view.selected_name == "Voice 2 gate");

    // The other tracks have none.
    rig.session.grid().select_track(rig.first);
    CHECK(rig.modulation.view().voices.empty());
    CHECK_FALSE(rig.modulation.view().selected);
}

TEST_CASE("What the notes of a MIDI Track have is listed as Sources, and mapped as mono",
          "[app][VOX-2][VOX-5][UI-5][UI-37]")
{
    VoiceRig rig;
    auto view = rig.modulation.view();
    REQUIRE(view.notes.size() == 7);
    CHECK(view.notes[0].name == "Note velocity");
    CHECK(view.notes[1].name == "Note pitch");
    CHECK(view.notes[2].name == "Note random");
    CHECK(view.notes[3].name == "Note bend");
    CHECK(view.notes[6].name == "Note release");
    const ModulationSource velocity = view.notes[0].source;
    rig.modulation.start_mapping(velocity);
    view = rig.modulation.view();
    CHECK(view.mapping_source == "Lead: Note velocity");
    CHECK(view.mapping_per_voice); // said before it is mapped
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());
    view = rig.modulation.view();
    CHECK_FALSE(view.can_be_per_voice); // it always is
    REQUIRE(view.amounts.size() == 1);
    CHECK(view.amounts[0].voices == "Mono");
    CHECK(view.amounts[0].source_unipolar);

    // An Audio Track has no notes.
    rig.session.grid().select_track(rig.first);
    CHECK(rig.modulation.view().notes.empty());
}

TEST_CASE("A Modulator of a MIDI Track is switched to a copy for each voice",
          "[app][VOX-1][VOX-5][UI-37]")
{
    VoiceRig rig;
    const auto target = rig.target(rig.lead);
    REQUIRE(rig.modulation.add_module(target, engine::Lfo{}).empty());
    const auto lfo =
        std::get<evenflow::engine::ModuleOutput>(*rig.modulation.view().selected).module;
    CHECK(rig.modulation.view().can_be_per_voice);
    CHECK_FALSE(rig.modulation.view().per_voice);
    rig.modulation.start_mapping(lfo);
    CHECK_FALSE(rig.modulation.view().mapping_per_voice);
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());
    CHECK(rig.modulation.view().amounts.at(0).voices.empty());
    REQUIRE(rig.modulation.set_per_voice(target, lfo, true).empty());
    CHECK(rig.modulation.view().per_voice);
    CHECK(rig.modulation.view().amounts.at(0).voices == "Mono");
    rig.session.undo();
    CHECK_FALSE(rig.modulation.view().per_voice);

    // An envelope there is from the start; elsewhere none can be.
    REQUIRE(rig.modulation.add_module(target, engine::Envelope{}).empty());
    CHECK(rig.modulation.view().per_voice);
    rig.session.grid().select_track(rig.first);
    const auto drums = rig.target(rig.first);
    REQUIRE(rig.modulation.add_module(drums, engine::Lfo{}).empty());
    const auto other =
        std::get<evenflow::engine::ModuleOutput>(*rig.modulation.view().selected).module;
    CHECK_FALSE(rig.modulation.view().can_be_per_voice);
    CHECK_FALSE(rig.modulation.set_per_voice(drums, other, true).empty());
}

TEST_CASE("A per-voice Source says it is per voice on the setting of another per-voice one",
          "[app][VOX-3][VOX-5][UI-37]")
{
    VoiceRig rig;
    const auto target = rig.target(rig.lead);
    REQUIRE(rig.modulation.add_module(target, engine::Lfo{}).empty());
    const auto lfo =
        std::get<evenflow::engine::ModuleOutput>(*rig.modulation.view().selected).module;
    const ModulationSource velocity = rig.modulation.view().notes.at(0).source;
    rig.modulation.start_mapping(velocity);
    REQUIRE(
        rig.modulation.click_setting(lfo, engine::ModulatorSetting::level).empty());
    // The LFO is one for all notes until it is switched.
    CHECK(rig.modulation.view().amounts.at(0).voices == "Mono");
    REQUIRE(rig.modulation.set_per_voice(target, lfo, true).empty());
    rig.modulation.select(velocity);
    CHECK(rig.modulation.view().amounts.at(0).voices == "Per voice");
}

TEST_CASE("A voice's gate is mapped to a volume as an LFO is", "[app][CV-17][MOD-10][MOD-16]")
{
    VoiceRig rig;
    const ModulationSource gate = rig.source(1, VoiceOutput::gate);
    rig.modulation.start_mapping(gate);
    // Also to that of another track, while that one is shown (MOD-11).
    rig.session.grid().select_track(rig.first);
    CHECK(rig.modulation.mapping());
    CHECK(rig.modulation.view().mapping == gate);
    CHECK(rig.modulation.view().mapping_source == "Lead: Voice 2 gate");
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.first)).empty());
    CHECK_FALSE(rig.modulation.mapping());
    REQUIRE(rig.amounts().size() == 1);
    CHECK(rig.amounts()[0].source == gate);

    rig.session.grid().select_track(rig.lead);
    const auto view = rig.modulation.view();
    REQUIRE(view.amounts.size() == 1);
    CHECK(view.amounts[0].destination == "Drums: Volume");
    // It goes one way as it is, so there is no switch for that.
    CHECK(view.amounts[0].source_unipolar);
    CHECK_FALSE(rig.modulation.set_unipolar(view.amounts[0].id, true).empty());
    CHECK_FALSE(rig.amounts()[0].unipolar);
}

TEST_CASE("Clicking a voice's pitch maps an LFO to it", "[app][CV-17][MOD-10]")
{
    VoiceRig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.lead), engine::Lfo{}).empty());
    const ModulationSource lfo = *rig.modulation.view().selected;
    CHECK_FALSE(rig.modulation.click_voice_pitch(rig.device, 0).empty()); // nothing is picked
    rig.modulation.start_mapping(lfo);
    REQUIRE(rig.modulation.click_voice_pitch(rig.device, 0).empty());
    auto view = rig.modulation.view();
    REQUIRE(view.amounts.size() == 1);
    CHECK(view.amounts[0].destination == "Lead: Voice 1 pitch");
    CHECK_FALSE(view.amounts[0].source_unipolar);
    CHECK(view.amounts[0].voices.empty());

    // Every note has its own there (VOX-3), of a Source of the same track only.
    const auto pitch = evenflow::engine::VoicePitchDestination{rig.device, 0};
    CHECK(rig.modulation.mapped_voices(pitch).empty()); // nothing is picked
    rig.modulation.start_mapping(view.notes.at(0).source);
    CHECK(rig.modulation.mapped_voices(pitch) == "Per voice");
    rig.modulation.cancel_mapping();
    rig.modulation.select(lfo);

    // A Range mapping is in semitones.
    REQUIRE(rig.modulation.set_mode(view.amounts[0].id, ModulationMode::range).empty());
    view = rig.modulation.view();
    CHECK(view.amounts[0].maximum_control.max == 12.0);
    CHECK(view.amounts[0].maximum_control.unit == "st");
    CHECK(view.amounts[0].minimum == Approx(-view.amounts[0].maximum));

    rig.modulation.start_mapping(lfo);
    CHECK_FALSE(rig.modulation.click_voice_pitch(rig.device, 2).empty()); // there are two
    CHECK_FALSE(rig.modulation.mapping());
    CHECK(rig.amounts().size() == 1);
}

TEST_CASE("Mapping from a voice that has gone stops", "[app][CV-17][MOD-10]")
{
    VoiceRig rig;
    rig.modulation.start_mapping(rig.source(1, VoiceOutput::velocity));
    rig.session.project().change_device<PitchGateDevice>(
        rig.id(rig.lead), rig.device, [](PitchGateDevice& device) { device.voices.resize(1); });
    CHECK_FALSE(rig.modulation.mapping());
    CHECK_FALSE(rig.modulation.view().mapping);
    CHECK_FALSE(rig.modulation.view().selected);
    CHECK(rig.modulation.click_track_volume(rig.id(rig.first))
          == "That voice is no longer in the Project.");
    CHECK(rig.amounts().empty());
}

TEST_CASE("Mapped into a module an output is at 100 %, and one of several is told by its name",
          "[app][cv][TOOL-2][TOOL-4][TOOL-5]")
{
    Rig rig;
    const auto target = rig.target(rig.first);
    REQUIRE(rig.modulation.add_module(target, engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    const auto module =
        rig.session.project().add_attenuverter(target.owner());
    const engine::ModulatorSettingDestination input{
        module, evenflow::engine::Attenuverter::channel};
    REQUIRE(rig.modulation.map(lfo, input).empty());
    REQUIRE(rig.modulation.map(module, input).empty()); // it may feed itself
    REQUIRE(mappings_of(rig.session.project()).size() == 2);
    for (const auto& amount : mappings_of(rig.session.project())) {
        CHECK(amount.strength == 1.0);
    }
    const std::string mix = rig.modulation.name_of(module);
    CHECK(mix.ends_with("ATT 1 Mix"));
    CHECK(rig.modulation.name_of(evenflow::engine::ModuleOutput(module, 1)).ends_with("ATT 1 Out 1"));
}
