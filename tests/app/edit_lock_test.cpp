// SPDX-License-Identifier: AGPL-3.0-or-later

// Lock (UI-110, UI-111): what it holds back, and what goes on.

#include "module_views.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_models.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/timeline_layout.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project_file.hpp>

#include "plugin_test_support.hpp"

#include "../engine/wav_writer.hpp"
#include "../support/mappings.hpp"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using evenflow::test::of_kind;
using evenflow::test::TempFolder;
using evenflow::test::mappings_of;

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
        REQUIRE(modulation.add_module(sources(), engine::Lfo{}).empty());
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
    engine::ModulatorId lfo() const { return of_kind<engine::Lfo>(modulation.view()).at(0).id; }
    engine::AmountId amount() { return mappings_of(project()).front().id; }
    engine::DeviceId effect() { return engine::id_of(project().tracks().front().devices.at(0)); }
    engine::DeviceId stack() { return engine::id_of(project().tracks().front().devices.at(1)); }
    engine::LayerId layer() const { return chain.view().stack->layers.front().id; }
};

using Deeds = std::vector<std::pair<const char*, std::function<void(Rig&)>>>;
using evenflow::test::of_kind;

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
        {"a new LFO",
         [](Rig& r) {
             CHECK_FALSE(r.modulation.add_module(r.sources(), engine::Lfo{}).empty());
         }},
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

namespace {

// A song on the Timeline: two clips that touch, one of notes with a curve, a Lane and a change
// of the tempo, with all models of the window.
struct Song {
    TempFolder scratch;
    TempFolder settings;
    engine::Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled", {}, {},
                           engine::LaunchQuantization::none()};
    PluginCatalog catalog;
    engine::TrackId sound{};
    engine::TrackId keys{};
    engine::ModulatorId curve{};
    engine::ClipId first{};
    engine::ClipId second{};
    engine::ClipId phrase{};
    engine::ModulationDestination volume;
    std::optional<ProjectModels> models;
    engine::OfflineRenderer renderer{
        engine, {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};
    timeline_layout::Sight sight{};
    int told = 0;

    Song()
    {
        const auto file = scratch.write(
            "Tone.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(96'000, 0.5F)}));
        (void)session.editor().edit("Set up", [&] {
            engine::Project& project = session.project();
            sound = project.add_audio_track("Sound");
            const auto tone =
                project.read_audio_clip(file, true, engine::MediaStorage::copy);
            first = project.place_clip(sound, tone, 0);
            second = project.place_clip(sound, tone, tone.length);
            keys = project.add_midi_track("Keys");
            phrase = project.create_midi_clip_at(keys, 0, 4 * quarter);
            curve = project.add_clip_modulation(keys);
            project.set_clip_curve(phrase, curve, {{.tick = 0, .value = 0.5}});
            volume = engine::TrackVolumeDestination{sound};
            project.set_automation(volume, {{.tick = 0, .value = -3.0}});
            project.set_tempo_changes({{.tick = 0, .tempo = engine::Tempo::from_bpm(120.0)},
                                       {.tick = 16 * quarter,
                                        .tempo = engine::Tempo::from_bpm(90.0)}});
        });
        models.emplace(session, engine, catalog, settings.path());
        models->open();
        session.edit_lock().on_held_back = [this] { ++told; };
        run();
    }
    void run()
    {
        session.editor().poll();
        (void)renderer.render(480);
        session.recorder().poll();
    }
    static constexpr engine::Tick quarter = engine::ticks_per_quarter_note;
    OpenProjectModels& open() { return *models->opened(); }
    TimelineEditor& edits() { return open().timeline_editor; }
    // As the user has it before an edit: a clip, or time over it.
    TimelineEditor& with_clip()
    {
        edits().select(first);
        return edits();
    }
    TimelineEditor& with_time()
    {
        edits().select_time(quarter, 2 * quarter, 0, 1);
        return edits();
    }
    std::string document() { return engine::project_document(session.project()); }
};

using SongDeeds = std::vector<std::pair<const char*, std::function<void(Song&)>>>;

} // namespace

TEST_CASE("Under Lock nothing on the Timeline is edited, and it says so", "[app][UI-132]")
{
    using Grip = TimelineEditor::Grip;
    using TempoRow = TempoModel::Row;
    constexpr engine::Tick quarter = Song::quarter;
    const SongDeeds held{
        {"a clip moved by keys", [](Song& s) { (void)s.with_clip().move_by(1, 0, s.sight); }},
        {"a clip dragged",
         [](Song& s) {
             s.with_clip().begin_drag(s.first, Grip::move, 0);
             s.edits().drag(12 * quarter, 0, false, true, s.sight);
             (void)s.edits().finish_drag();
         }},
        {"a clip trimmed",
         [](Song& s) { (void)s.with_clip().change_by(Grip::end, -1, s.sight); }},
        {"a clip slipped",
         [](Song& s) { (void)s.with_clip().change_by(Grip::slip, 1, s.sight); }},
        {"a clip split", [](Song& s) { (void)s.with_time().split(); }},
        {"a fade",
         [](Song& s) {
             s.edits().begin_fade(s.first, false);
             s.edits().drag_fade(quarter, true, s.sight);
             (void)s.edits().finish_fade();
         }},
        {"a crossfade", [](Song& s) { (void)s.with_clip().crossfade(); }},
        {"a clip reversed", [](Song& s) { (void)s.with_clip().reverse(); }},
        {"the tempo of a clip", [](Song& s) { (void)s.with_clip().take_tempo(); }},
        {"clips deleted", [](Song& s) { (void)s.with_clip().remove(); }},
        {"clips duplicated", [](Song& s) { (void)s.with_clip().duplicate(); }},
        {"clips cropped", [](Song& s) { (void)s.with_time().crop(); }},
        {"time inserted", [](Song& s) { (void)s.with_time().insert_time(); }},
        {"time removed", [](Song& s) { (void)s.with_time().remove_time(); }},
        {"clips pasted",
         [](Song& s) {
             const auto copied = s.with_clip().copied();
             (void)s.edits().paste(copied);
         }},
        {"a clip made",
         [](Song& s) { (void)s.edits().add_clip(s.keys, 20 * quarter, std::nullopt, s.sight); }},
        {"clips consolidated",
         [](Song& s) {
             (void)s.with_time();
             CHECK(s.open().consolidator.begin() == EditLock::message);
         }},
        {"points", [](Song& s) { (void)s.open().lanes.set_points(s.volume, {}, "Points"); }},
        {"a Lane's automation", [](Song& s) { (void)s.open().lanes.remove(s.volume); }},
        {"the loop range",
         [](Song& s) { (void)s.open().timeline.set_loop_range({quarter, 5 * quarter}); }},
        {"a change of tempo",
         [](Song& s) { (void)s.open().tempo.add(TempoRow::tempo, 8 * quarter); }},
        {"a change of time signature",
         [](Song& s) { (void)s.open().tempo.add(TempoRow::time_signature, 8 * quarter); }},
        {"another tempo there",
         [](Song& s) { (void)s.open().tempo.set_text(TempoRow::tempo, 16 * quarter, "100"); }},
        {"a ramp", [](Song& s) { (void)s.open().tempo.set_ramps(0, true); }},
        {"a change removed",
         [](Song& s) { (void)s.open().tempo.remove(TempoRow::tempo, 16 * quarter); }},
        {"a Source for clips", [](Song& s) {
             s.session.grid().select_track(*s.session.grid().track_position(s.sound));
             (void)s.with_clip();
             (void)s.open().curves.add_source();
         }},
        {"recording",
         [](Song& s) {
             s.session.recorder().toggle();
             CHECK(s.session.recorder().state() == RecordModel::State::off);
         }},
    };
    Song song;
    const std::string before = song.document();
    for (const auto& [what, try_it] : held) {
        CAPTURE(what);
        song.session.edit_lock().set(true);
        song.told = 0;
        try_it(song);
        CHECK(song.told > 0);
        CHECK(song.document() == before);
        // Without it the same does something, or there would be nothing to hold back.
        if (std::string_view(what) != "recording" && std::string_view(what) != "clips consolidated") {
            song.session.edit_lock().set(false);
            try_it(song);
            CHECK(song.document() != before);
            REQUIRE(song.session.undo());
            CHECK(song.document() == before);
        }
    }
}

TEST_CASE("Under Lock no note, groove, tuning, place, mapping or frozen track is changed",
          "[app][UI-168]")
{
    constexpr engine::Tick quarter = Song::quarter;
    Song song;
    engine::PlaceId verse{};
    engine::ControllerMappingId knob{};
    (void)song.session.editor().edit("Set up", [&] {
        engine::Project& project = song.session.project();
        project.add_midi_note(song.phrase, {.pitch = 61, .start = 100, .length = quarter / 2});
        project.add_midi_note(song.phrase, {.pitch = 64, .start = quarter, .length = quarter / 2});
        verse = project.add_place(8 * quarter, "Verse");
        knob = project.add_controller_mapping(
            {.port = "Desk",
             .control = {.kind = engine::ControlKind::control_change, .number = 21},
             .destination = song.volume,
             .minimum = -60.0,
             .maximum = 0.0});
    });
    // The notes as the user has them: all selected.
    const auto notes = [](Song& s) -> NoteEditorModel& {
        s.edits().select(s.phrase);
        s.models->notes.set_size(1200, 240);
        s.models->notes.refresh();
        (void)s.models->notes.select_all(s.models->notes.view().target);
        return s.models->notes;
    };
    const auto of_notes = [&notes](const auto& change) {
        return [&notes, change](Song& s) {
            NoteEditorModel& all = notes(s);
            REQUIRE(all.selected_count() == 2);
            (void)change(all, all.view().target);
        };
    };
    using Notes = NoteEditorModel;
    using At = Notes::Target;
    const SongDeeds held{
        {"notes quantized", of_notes([](Notes& n, const At& at) { return n.quantize(at); })},
        {"notes humanized", of_notes([](Notes& n, const At& at) { return n.humanize(at); })},
        {"notes switched off",
         of_notes([](Notes& n, const At& at) { return n.switch_off(at, true); })},
        {"the chance of notes",
         of_notes([](Notes& n, const At& at) { return n.set_chance(at, 40); })},
        {"repeats", of_notes([](Notes& n, const At& at) { return n.set_repeats(at, 3); })},
        {"notes split", of_notes([](Notes& n, const At& at) { return n.split_into(at, 2); })},
        {"legato", of_notes([](Notes& n, const At& at) { return n.make_legato(at); })},
        {"a scale",
         of_notes([](Notes& n, const At& at) {
             return n.set_scale(at, engine::Scale{.root = 2, .steps = 0b101010110101});
         })},
        {"a groove",
         of_notes([](Notes& n, const At& at) { return n.set_groove(at, engine::factory_grooves().at(0)); })},
        {"the tuning",
         [](Song& s) { (void)s.models->tunings.set_bend_range(s.keys, 12.0); }},
        {"a new place", [](Song& s) { (void)s.open().places.add(12 * quarter); }},
        {"a place moved", [&](Song& s) { (void)s.open().places.move(verse, 10 * quarter); }},
        {"a place renamed", [&](Song& s) { (void)s.open().places.rename(verse, "Drop"); }},
        {"a place that stops", [&](Song& s) { (void)s.open().places.set_stops(verse, true); }},
        {"a place deleted", [&](Song& s) { (void)s.open().places.remove(verse); }},
        {"a mapping's mode",
         [&](Song& s) {
             (void)s.open().controllers.set_mode(knob, ControllerMapModel::Mode::scale);
         }},
        {"a mapping removed", [&](Song& s) { (void)s.open().controllers.remove(knob); }},
    };
    const std::string before = song.document();
    for (const auto& [what, try_it] : held) {
        CAPTURE(what);
        song.session.edit_lock().set(true);
        song.told = 0;
        try_it(song);
        CHECK(song.told > 0);
        CHECK(song.document() == before);
        song.session.edit_lock().set(false);
        try_it(song);
        CHECK(song.document() != before);
        REQUIRE(song.session.undo());
        CHECK(song.document() == before);
    }

    // What goes on for a while does not begin.
    song.session.edit_lock().set(true);
    song.told = 0;
    FreezeModel& freezing = song.open().freezing;
    CHECK(freezing.freeze({song.sound}) == EditLock::message);
    CHECK(freezing.bounce(engine::all_clips_of(song.session.project(), song.sound), {})
          == EditLock::message);
    CHECK_FALSE(freezing.busy());
    song.open().controllers.start();
    CHECK_FALSE(song.open().controllers.on());
    CHECK(song.told >= 3);
    CHECK(song.document() == before);
}

TEST_CASE("Under Lock places are gone to, and the tempo is shared", "[app][UI-168]")
{
    Song song;
    engine::PlaceId verse{};
    (void)song.session.editor().edit(
        "Set up", [&] { verse = song.session.project().add_place(8 * Song::quarter, "Verse"); });
    song.session.edit_lock().set(true);
    song.open().places.go(verse);
    song.run();
    CHECK(song.open().places.position() == 8 * Song::quarter);
    song.session.mixer().set_cue_mix(0.25);
    CHECK(song.session.mixer().cue_mix() == 0.25);
    song.models->tempo_sync.set_together(true);
    CHECK(song.models->tempo_sync.together());
    CHECK(song.told == 0);
}

TEST_CASE("Under Lock the Timeline is played, and a recording ends", "[app][UI-132]")
{
    Song song;
    song.session.recorder().toggle();
    song.session.edit_lock().set(true);
    const std::string before = song.document();
    song.open().timeline.locate(4 * Song::quarter);
    song.open().timeline.set_loops(true);
    song.session.grid().all_back_to_timeline();
    REQUIRE(song.engine.transport().play());
    song.run();
    CHECK(song.session.recorder().state() == RecordModel::State::records);
    REQUIRE(song.session.mixer().set_volume_db(0, -20.0).empty()); // taken over
    song.run();
    song.open().lanes.release(song.volume);
    CHECK(song.told == 0);
    song.session.recorder().toggle();
    CHECK(song.session.recorder().state() == RecordModel::State::off);
    for (int n = 0; n < 5; ++n) {
        song.run();
    }
    const auto result = song.session.recorder().take_result();
    REQUIRE(result);
    CHECK(result->written);
    CHECK(song.document() != before);
    CHECK(song.told == 0);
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
        {"the crossfader", [](Rig& r) { r.mixer().set_crossfader(0.5); }},
        {"a side of it", [](Rig& r) { r.mixer().toggle_side(0, engine::CrossfadeSide::a); }},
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
             CHECK(r.modulation.set_setting(r.lfo(), engine::LfoSetting::waveform,
                                             static_cast<double>(engine::LfoWaveform::square))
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
