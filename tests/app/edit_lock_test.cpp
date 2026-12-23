// SPDX-License-Identifier: AGPL-3.0-or-later

// Lock (UI-110, UI-111): what it holds back, and what goes on.

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project_file.hpp>

#include "plugin_test_support.hpp"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using evenflow::test::TempFolder;

namespace {

// An audio track with an effect, a Stack, an LFO mapped to its volume, and a MIDI track
// with a clip.
struct Rig {
    TempFolder scratch;
    engine::Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    ModulationModel modulation{session, engine};
    int told = 0;

    Rig()
    {
        grid().select_track(0);
        REQUIRE(chain.add_effect(target(), engine::EffectKind::utility).empty());
        REQUIRE(chain.add_effect_stack(target()).empty());
        REQUIRE(modulation.add_lfo(sources()).empty());
        REQUIRE(modulation.map(lfo(), engine::TrackVolumeDestination{track()}).empty());
        const std::size_t midi = grid().add_midi_track();
        REQUIRE(grid().create_midi_clip(midi, 0).empty());
        grid().rename_track(1, "Notes");
        grid().select_track(0);
        session.edit_lock().on_held_back = [this] { ++told; };
    }
    GridModel& grid() { return session.grid(); }
    MixerModel& mixer() { return session.mixer(); }
    engine::Project& project() { return session.project(); }
    std::string document() { return engine::project_document(project()); }
    engine::TrackId track() { return project().tracks().front().id; }
    ChainModel::Target target() const { return chain.view().target; }
    ModulationModel::Target sources() { return {session.generation(), track()}; }
    engine::ModulatorId lfo() const { return modulation.view().lfos.at(0).id; }
    engine::AmountId amount() { return project().amounts().front().id; }
    engine::DeviceId effect() { return engine::id_of(project().tracks().front().devices.at(0)); }
    engine::DeviceId stack() { return engine::id_of(project().tracks().front().devices.at(1)); }
    engine::LayerId layer() const { return chain.view().stack->layers.front().id; }
};

using Deeds = std::vector<std::pair<const char*, std::function<void(Rig&)>>>;

} // namespace

TEST_CASE("Under Lock nothing is added, moved, deleted, renamed, copied or mapped, and it says so",
          "[app][UI-110]")
{
    const engine::Colour red{.red = 200, .green = 0, .blue = 0};
    const Deeds held{
        {"undo", [](Rig& r) { CHECK_FALSE(r.session.undo()); }},
        {"redo", [](Rig& r) { CHECK_FALSE(r.session.redo()); }},
        {"the history", [](Rig& r) { CHECK_FALSE(r.session.go_to(0)); }},
        {"a new Audio Track", [](Rig& r) { (void)r.grid().add_audio_track(); }},
        {"a new MIDI Track", [](Rig& r) { (void)r.grid().add_midi_track(); }},
        {"a new Group", [](Rig& r) { (void)r.grid().add_group(); }},
        {"a new Return", [](Rig& r) { (void)r.grid().add_return(); }},
        {"a track deleted", [](Rig& r) { r.grid().remove_track(0); }},
        {"a track copied", [](Rig& r) { (void)r.grid().duplicate_track(0); }},
        {"a track renamed", [](Rig& r) { r.grid().rename_track(0, "Drums"); }},
        {"a track coloured", [&](Rig& r) { r.grid().set_track_colour(0, red); }},
        {"a track moved", [](Rig& r) { (void)r.grid().move_track_right(0); }},
        {"tracks grouped", [](Rig& r) { CHECK_FALSE(r.grid().group_selection()); }},
        {"a new Scene", [](Rig& r) { (void)r.grid().add_scene(); }},
        {"a Scene deleted", [](Rig& r) { r.grid().remove_scene(1); }},
        {"a Scene moved", [](Rig& r) { r.grid().move_scene(0, 1); }},
        {"a clip made",
         [](Rig& r) { CHECK(r.grid().create_midi_clip(1, 1) == EditLock::message); }},
        {"a clip deleted", [](Rig& r) { r.grid().remove_clip(1, 0); }},
        {"a clip moved",
         [](Rig& r) { CHECK(r.grid().move_clip(1, 0, 1, 2) == EditLock::message); }},
        {"a clip copied",
         [](Rig& r) { CHECK(r.grid().copy_clip(1, 0, 1, 2) == EditLock::message); }},
        {"a file imported",
         [](Rig& r) { CHECK(r.grid().import_file(0, 0, "none.wav") == EditLock::message); }},
        {"an output", [](Rig& r) { r.mixer().set_delay(0, 10.0); }},
        {"a new effect",
         [](Rig& r) {
             CHECK(r.chain.add_effect(r.target(), engine::EffectKind::delay) == EditLock::message);
         }},
        {"an effect removed",
         [](Rig& r) { CHECK_FALSE(r.chain.remove_effect(r.target(), r.effect()).empty()); }},
        {"an effect moved",
         [](Rig& r) { CHECK_FALSE(r.chain.move_effect(r.target(), r.effect(), 2).empty()); }},
        {"a new Layer",
         [](Rig& r) { CHECK_FALSE(r.chain.add_layer(r.target(), r.stack()).empty()); }},
        {"a Layer renamed",
         [](Rig& r) { CHECK_FALSE(r.chain.rename_layer(r.target(), r.layer(), "Air").empty()); }},
        {"a new LFO", [](Rig& r) { CHECK_FALSE(r.modulation.add_lfo(r.sources()).empty()); }},
        {"an LFO removed",
         [](Rig& r) { CHECK_FALSE(r.modulation.remove_modulator(r.sources(), r.lfo()).empty()); }},
        {"an LFO renamed",
         [](Rig& r) {
             CHECK_FALSE(r.modulation.rename_modulator(r.sources(), r.lfo(), "Slow").empty());
         }},
        {"a mapping started",
         [](Rig& r) {
             r.modulation.start_mapping(r.lfo());
             CHECK_FALSE(r.modulation.mapping());
         }},
        {"a mapping made",
         [](Rig& r) {
             CHECK_FALSE(
                 r.modulation.map(r.lfo(), engine::TrackPanDestination{r.track()}).empty());
         }},
        {"a mapping moved",
         [](Rig& r) {
             CHECK_FALSE(
                 r.modulation.move_amount(r.amount(), engine::TrackPanDestination{r.track()})
                     .empty());
         }},
        {"a mapping removed",
         [](Rig& r) { CHECK_FALSE(r.modulation.remove_amount(r.amount()).empty()); }},
    };
    Rig rig;
    REQUIRE(rig.session.undo()); // so that there is something to redo
    rig.session.edit_lock().set(true);
    const std::string before = rig.document();
    for (const auto& [what, try_it] : held) {
        CAPTURE(what);
        rig.told = 0;
        try_it(rig);
        CHECK(rig.told > 0);
        CHECK(rig.document() == before);
    }
    rig.session.edit_lock().set(false);
    rig.told = 0;
    CHECK(rig.session.redo());
    CHECK(rig.told == 0);
}

TEST_CASE("Under Lock playing goes on", "[app][UI-111]")
{
    const Deeds go_on{
        {"the tempo", [](Rig& r) { r.session.set_tempo(engine::Tempo::from_bpm(97.0)); }},
        {"the launch quantization",
         [](Rig& r) { r.grid().set_launch_quantization(engine::LaunchQuantization::none()); }},
        {"Next Actions", [](Rig& r) { r.grid().set_next_actions(!r.grid().next_actions()); }},
        {"a volume", [](Rig& r) { CHECK(r.mixer().set_volume_db(0, -7.0).empty()); }},
        {"a pan", [](Rig& r) { CHECK(r.mixer().set_pan(0, 0.5).empty()); }},
        {"Mute", [](Rig& r) { CHECK(r.mixer().set_mute(0, true).empty()); }},
        {"Solo", [](Rig& r) { r.mixer().toggle_solo(0, false); }},
        {"Main's volume", [](Rig& r) { r.mixer().set_main_volume_db(-3.0); }},
        {"an effect's setting",
         [](Rig& r) {
             CHECK(r.chain.set_effect_setting(r.target(), r.effect(), 3, 40.0).empty());
         }},
        {"an effect switched off",
         [](Rig& r) {
             CHECK(r.chain.set_device_enabled(r.target(), r.effect(), false).empty());
         }},
        {"A and B", [](Rig& r) { CHECK(r.chain.switch_state(r.target(), r.effect()).empty()); }},
        {"a Layer's volume",
         [](Rig& r) {
             CHECK(r.chain.set_layer_volume(r.target(), r.layer(), -9.0).empty());
         }},
        {"a Layer's Mute",
         [](Rig& r) { CHECK(r.chain.set_layer_mute(r.target(), r.layer(), true).empty()); }},
        {"a Macro",
         [](Rig& r) {
             CHECK(r.modulation.set_macro_value(r.modulation.view().macros.at(0).id, 40.0)
                       .empty());
         }},
        {"an LFO's waveform",
         [](Rig& r) {
             CHECK(r.modulation.set_lfo_waveform(r.sources(), r.lfo(), engine::LfoWaveform::square)
                       .empty());
         }},
        {"a mapping's strength",
         [](Rig& r) { CHECK(r.modulation.set_strength(r.amount(), -0.5).empty()); }},
    };
    Rig rig;
    rig.session.edit_lock().set(true);
    for (const auto& [what, do_it] : go_on) {
        CAPTURE(what);
        const std::string before = rig.document();
        do_it(rig);
        CHECK(rig.document() != before);
    }
    // Selecting, launching and stopping are no edits.
    rig.grid().select_scene(0);
    rig.grid().launch_scene(0);
    rig.grid().stop_all_sound();
    CHECK(rig.told == 0);

    // It is none of the Project's.
    rig.session.save_as(rig.scratch.path() / "Saved");
    rig.session.open(rig.scratch.path() / "Saved");
    CHECK(rig.session.edit_lock().on());
}
