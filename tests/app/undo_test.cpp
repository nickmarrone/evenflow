// SPDX-License-Identifier: AGPL-3.0-or-later

// Undo and redo through the session and every model that edits the Project
// (PRJ-30, PRJ-31): one step per edit or gesture, the document given back to
// the byte, unsaved changes and autosave, and the engine following along.

#include "plugin_test_support.hpp"

#include "module_views.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/note_editor_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test_plugins::Kind;
using namespace std::chrono_literals;
namespace engine = evenflow::engine;
using evenflow::test::of_kind;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

PluginChoice choice_of(Kind kind)
{
    const auto plugin = found_plugin(kind);
    return {plugin.format, plugin.id, plugin.name, plugin.vendor};
}

struct Rig {
    TempFolder scratch;
    TempFolder elsewhere;
    TempFolder sources;
    TempFolder cache;
    Engine engine;
    Autosaver::Time now{};
    ProjectSession session{engine, scratch.path() / "Untitled",
                           MediaServices{.cache = std::make_shared<DecodeCache>(cache.path()),
                                         .worker = nullptr},
                           [this] { return now; }};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog,
                     [] { return DevicePorts{{{"Pitch", 10.0}}, {"Synth"}}; }};
    GroovesModel grooves{session, engine};
    ClipModel clips{session, grooves};
    NoteEditorModel notes{session, engine, grooves};
    ModulationModel modulation{session, engine};

    Rig()
    {
        PluginScanResult result;
        result.report.plugins = {found_plugin(Kind::recorder_instrument),
                                 found_plugin(Kind::recorder_effect)};
        catalog.scan_done(result);
    }

    GridModel& grid() { return session.grid(); }
    MixerModel& mixer() { return session.mixer(); }
    UndoHistory& history() { return session.history(); }
    std::string document() { return project_document(session.project()); }
    std::size_t at(TrackId track) { return grid().track_position(track).value(); }

    std::filesystem::path wav(const std::string& name)
    {
        return sources.write(name, evenflow::test::float_wav_file(
                                       48000, {std::vector<float>(4800, 0.5f)}));
    }
    ClipModel::Target select_clip(TrackId track, std::size_t scene)
    {
        grid().select_slot(at(track), scene);
        return clips.view().target;
    }
    ChainModel::Target select_track(TrackId track)
    {
        grid().select_track(at(track));
        return chain.view().target;
    }
    const MidiClip& midi_clip(TrackId track)
    {
        return *session.project().tracks().at(at(track)).slots.at(0).clip.midi();
    }
    AmountId amount() { return modulation.view().amounts.at(0).id; }
    NoteEditorModel::Target show_notes(TrackId track, std::size_t scene)
    {
        grid().select_slot(at(track), scene);
        notes.set_size(1200, 240);
        (void)notes.refresh();
        return notes.view().target;
    }
};

} // namespace

TEST_CASE("Fifty edits of every kind, undone, give back the document; redone, the last one",
          "[app][PRJ-30][PRJ-31][MID-29]")
{
    Rig rig;
    const std::string start = rig.document();
    REQUIRE_FALSE(rig.history().can_undo());

    TrackId audio{};
    TrackId midi{};
    TrackId spare{};
    const Colour red{.red = 200, .green = 20, .blue = 20};
    const auto gesture_drag = [](const std::function<void(Gesture)>& move) {
        const Gesture drag = Gesture::start();
        move(drag);
    };

    // Each edit, with the name its step should have. Positions are looked up
    // by id each time, as the edits move tracks and Scenes around.
    const std::vector<std::pair<std::string, std::function<void()>>> edits{
        // The Grid.
        {"Add Audio Track", [&] { spare = rig.grid().track_id(rig.grid().add_audio_track()); }},
        {"Add MIDI Track", [&] { midi = rig.grid().track_id(rig.grid().add_midi_track()); }},
        {"Add Group", [&] { (void)rig.grid().add_group(); }},
        {"Group Tracks",
         [&] {
             rig.grid().select_track(rig.at(spare));
             rig.grid().toggle_track(rig.at(midi));
             (void)rig.grid().group_selection();
         }},
        {"Ungroup", [&] { (void)rig.grid().ungroup_selection(); }},
        {"Rename Track",
         [&] {
             audio = rig.grid().track_id(0);
             rig.grid().rename_track(rig.at(audio), "Drums");
         }},
        {"Change Track Colour", [&] { rig.grid().set_track_colour(rig.at(midi), red); }},
        {"Import File", [&] { REQUIRE(rig.grid().import_file(rig.at(audio), 0, rig.wav("kick.wav")).empty()); }},
        {"Create MIDI Clip", [&] { REQUIRE(rig.grid().create_midi_clip(rig.at(midi), 0).empty()); }},
        {"Add Scene", [&] { (void)rig.grid().add_scene("Outro"); }},
        {"Rename Scene", [&] { rig.grid().rename_scene(0, "Intro"); }},
        {"Change Scene Colour", [&] { rig.grid().set_scene_colour(1, red); }},
        {"Duplicate Clip", [&] { REQUIRE(rig.grid().duplicate_clip(rig.at(audio), 0) == 1u); }},
        {"Move Clip", [&] { REQUIRE(rig.grid().move_clip(rig.at(audio), 1, rig.at(audio), 3).empty()); }},
        {"Copy Clip", [&] { REQUIRE(rig.grid().copy_clip(rig.at(midi), 0, rig.at(midi), 2).empty()); }},
        {"Rename Clip", [&] { rig.grid().rename_clip(rig.at(audio), 0, "Kick"); }},
        {"Change Clip Colour", [&] { rig.grid().set_clip_colour(rig.at(midi), 2, red); }},
        {"Duplicate Scene", [&] { (void)rig.grid().duplicate_scene(2); }},
        {"Move Scene", [&] { rig.grid().move_scene(5, 7); }},
        {"Move Track", [&] { rig.grid().move_track(rig.at(midi), 0); }},
        {"Change Launch Quantization", [&] { rig.grid().set_launch_quantization(LaunchQuantization::none()); }},
        {"Change Clip Launch Quantization",
         [&] {
             rig.grid().set_clip_launch_quantization(
                 rig.at(audio), 0, LaunchQuantization{.grid =
                     QuantizationGrid::quarter_note, .triplet = false});
         }},
        // The mixer: a drag of several moves is one step.
        {"Change Volume",
         [&] {
             gesture_drag([&](Gesture drag) {
                 for (double db = -1.0; db >= -9.0; db -= 1.0) {
                     rig.mixer().set_volume_db(rig.at(audio), db, drag);
                 }
             });
         }},
        {"Change Pan", [&] { rig.mixer().set_pan(rig.at(midi), -0.5); }},
        {"Mute Track", [&] { rig.mixer().set_mute(rig.at(spare), true); }},
        {"Unmute Track", [&] { rig.mixer().set_mute(rig.at(spare), false); }},
        {"Solo Track", [&] { rig.mixer().toggle_solo(rig.at(audio), false); }},
        {"Unsolo Track", [&] { rig.mixer().toggle_solo(rig.at(audio), false); }},
        {"Change Main Volume", [&] { rig.mixer().set_main_volume_db(-2.0); }},
        {"Move Crossfader", [&] { rig.mixer().set_crossfader(0.5); }},
        {"Change Crossfader Curve",
         [&] { rig.mixer().set_crossfade_curve(engine::CrossfadeCurve::cut); }},
        {"Change Crossfader Side",
         [&] { rig.mixer().toggle_side(rig.at(audio), engine::CrossfadeSide::b); }},
        // Clip properties.
        {"Rename Clip", [&] { CHECK(rig.clips.set_name(rig.select_clip(audio, 0), "Big Kick").empty()); }},
        {"Change Clip Gain",
         [&] {
             const auto target = rig.select_clip(audio, 0);
             gesture_drag([&](Gesture drag) {
                 for (double db = 1.0; db <= 6.0; db += 1.0) {
                     CHECK(rig.clips.set_gain_db(target, db, drag).empty());
                 }
             });
         }},
        {"Deactivate Clip", [&] { CHECK(rig.clips.set_active(rig.select_clip(audio, 0), false).empty()); }},
        {"Activate Clip", [&] { CHECK(rig.clips.set_active(rig.select_clip(audio, 0), true).empty()); }},
        {"Turn Declick Off", [&] { CHECK(rig.clips.set_declick(rig.select_clip(audio, 0), false).empty()); }},
        {"Turn Declick On", [&] { CHECK(rig.clips.set_declick(rig.select_clip(audio, 0), true).empty()); }},
        {"Preserve Formants",
         [&] { CHECK(rig.clips.set_preserve_formants(rig.select_clip(audio, 0), true).empty()); }},
        {"Do Not Preserve Formants",
         [&] { CHECK(rig.clips.set_preserve_formants(rig.select_clip(audio, 0), false).empty()); }},
        {"Change Stretch Mode",
         [&] {
             CHECK(rig.clips.set_stretch_mode(rig.select_clip(audio, 0), StretchMode::repitch)
                       .empty());
         }},
        {"Turn Stretch Off", [&] { CHECK(rig.clips.set_stretch(rig.select_clip(audio, 0), false).empty()); }},
        {"Turn Stretch On", [&] { CHECK(rig.clips.set_stretch(rig.select_clip(audio, 0), true).empty()); }},
        {"Change Clip End",
         [&] {
             CHECK(rig.clips.set_position(rig.select_clip(midi, 0), ClipModel::Field::end, "1.3").empty());
         }},
        {"Turn Loop Off", [&] { CHECK(rig.clips.set_loop(rig.select_clip(midi, 0), false).empty()); }},
        {"Turn Loop On", [&] { CHECK(rig.clips.set_loop(rig.select_clip(midi, 0), true).empty()); }},
        {"Change Clip Time Signature",
         [&] {
             CHECK(rig.clips.set_time_signature(rig.select_clip(midi, 2),
                                                TimeSignature{.numerator = 3, .denominator = 4})
                       .empty());
         }},
        // Notes.
        {"Add Note",
         [&] {
             const auto target = rig.show_notes(midi, 0);
             CHECK(rig.notes.double_click(target, rig.notes.x_of(0) + 2, rig.notes.y_of(60) + 5)
                       .message.empty());
         }},
        {"Add Note",
         [&] {
             const auto target = rig.show_notes(midi, 0);
             CHECK(rig.notes.double_click(target, rig.notes.x_of(ticks_per_quarter_note) + 2,
                                          rig.notes.y_of(64) + 5)
                       .message.empty());
         }},
        {"Move Notes",
         [&] {
             const auto target = rig.show_notes(midi, 0);
             (void)rig.notes.select_all(target);
             CHECK(rig.notes.nudge(target, 0, 2).message.empty());
         }},
        {"Change Velocity",
         [&] { CHECK(rig.notes.set_velocity(rig.show_notes(midi, 0), 64).message.empty()); }},
        {"Delete Notes",
         [&] { CHECK(rig.notes.delete_selected(rig.show_notes(midi, 0)).message.empty()); }},
        {"Add Note",
         [&] {
             const auto target = rig.show_notes(midi, 0);
             CHECK(rig.notes.double_click(target, rig.notes.x_of(0) + 2, rig.notes.y_of(62) + 5)
                       .message.empty());
         }},
        {"Copy Notes",
         [&] {
             const auto target = rig.show_notes(midi, 0);
             const int x = rig.notes.x_of(0) + 10;
             (void)rig.notes.press(target, x, rig.notes.y_of(62) + 5, false);
             (void)rig.notes.drag(x, rig.notes.y_of(65) + 5, true);
             CHECK(rig.notes.release(x, rig.notes.y_of(65) + 5, true).message.empty());
         }},
        {"Resize Notes",
         [&] {
             const auto target = rig.show_notes(midi, 0);
             const Tick end = rig.midi_clip(midi).notes.at(0).length;
             const int from = rig.notes.x_of(end) - 1;
             const int to = rig.notes.x_of(end + ticks_per_quarter_note) - 1;
             const int y = rig.notes.y_of(62) + 5;
             (void)rig.notes.press(target, from, y, false);
             (void)rig.notes.drag(to, y, false);
             CHECK(rig.notes.release(to, y, false).message.empty());
         }},
        {"Delete Note",
         [&] {
             const auto target = rig.show_notes(midi, 0);
             CHECK(rig.notes.double_click(target, rig.notes.x_of(0) + 10, rig.notes.y_of(65) + 5)
                       .message.empty());
         }},
        // Modulation.
        {"Add LFO",
         [&] {
             rig.grid().select_track(rig.at(audio));
             CHECK(rig.modulation.add_module(rig.modulation.view().track.value(), engine::Lfo{})
                         .empty());
         }},
        {"Map Modulation",
         [&] {
             rig.modulation.start_mapping(of_kind<engine::Lfo>(rig.modulation.view()).at(0).id);
             CHECK(rig.modulation.click_track_volume(audio).empty());
         }},
        {"Make Mapping Unipolar", [&] { CHECK(rig.modulation.set_unipolar(rig.amount(), true).empty()); }},
        {"Make Mapping Bipolar", [&] { CHECK(rig.modulation.set_unipolar(rig.amount(), false).empty()); }},
        {"Change Mapping to Range",
         [&] { CHECK(rig.modulation.set_mode(rig.amount(), ModulationMode::range).empty()); }},
        {"Change Mapping to Offset",
         [&] { CHECK(rig.modulation.set_mode(rig.amount(), ModulationMode::offset).empty()); }},
        // The chain.
        {"Add CV Level Device", [&] { CHECK(rig.chain.add_cv_level_device(rig.select_track(midi)).empty()); }},
        {"Change CV Level",
         [&] {
             const auto target = rig.select_track(midi);
             const DeviceId device = rig.chain.view().cv_devices.at(0).id;
             gesture_drag([&](Gesture drag) {
                 for (double volts = 0.5; volts <= 3.0; volts += 0.5) {
                     CHECK(rig.chain.set_cv_level(target, device, volts, drag).empty());
                 }
             });
         }},
        {"Change Hardware CV Out",
         [&] {
             const auto target = rig.select_track(midi);
             CHECK(rig.chain.set_cv_output(target, rig.chain.view().cv_devices.at(0).id, std::nullopt)
                       .empty());
         }},
        {"Add Clock Device", [&] { CHECK(rig.chain.add_clock_device(rig.select_track(midi)).empty()); }},
        {"Change Clock Rate",
         [&] {
             const auto target = rig.select_track(midi);
             CHECK(rig.chain.set_clock_rate(target, rig.chain.view().clock_devices.at(0).id, 24)
                       .empty());
         }},
        {"Change Clock Pulse Width Mode",
         [&] {
             const auto target = rig.select_track(midi);
             CHECK(rig.chain
                       .set_clock_width_mode(target, rig.chain.view().clock_devices.at(0).id,
                                             ClockWidthMode::milliseconds)
                       .empty());
         }},
        {"Change Clock Pulse Width",
         [&] {
             const auto target = rig.select_track(midi);
             const DeviceId device = rig.chain.view().clock_devices.at(0).id;
             gesture_drag([&](Gesture drag) {
                 for (double ms = 2.0; ms <= 6.0; ms += 1.0) {
                     CHECK(rig.chain.set_clock_width(target, device, ms, drag).empty());
                 }
             });
         }},
        {"Change Clock Output",
         [&] {
             const auto target = rig.select_track(midi);
             CHECK(rig.chain
                       .set_clock_output(target, rig.chain.view().clock_devices.at(0).id,
                                         &ClockDevice::output, std::nullopt)
                       .empty());
         }},
        {"Change Clock Reset Width",
         [&] {
             const auto target = rig.select_track(midi);
             const DeviceId device = rig.chain.view().clock_devices.at(0).id;
             gesture_drag([&](Gesture drag) {
                 for (double ms = 2.0; ms <= 6.0; ms += 1.0) {
                     CHECK(rig.chain.set_clock_reset_width(target, device, ms, drag).empty());
                 }
             });
         }},
        {"Remove Clock Device",
         [&] {
             const auto target = rig.select_track(midi);
             CHECK(rig.chain.remove_clock_device(target, rig.chain.view().clock_devices.at(0).id)
                       .empty());
         }},
        {"Change MIDI Port", [&] { CHECK(rig.chain.set_midi_port(rig.select_track(midi), "Synth").empty()); }},
        {"Change MIDI Channel", [&] { CHECK(rig.chain.set_midi_channel(rig.select_track(midi), 5).empty()); }},
        {"Choose Instrument",
         [&] {
             CHECK(rig.chain.choose_instrument(rig.select_track(midi), choice_of(Kind::recorder_instrument))
                       .empty());
         }},
        {"Add Effect",
         [&] { CHECK(rig.chain.add_effect(rig.select_track(audio), choice_of(Kind::recorder_effect)).empty()); }},
        {"Remove Instrument", [&] { CHECK(rig.chain.remove_instrument(rig.select_track(midi)).empty()); }},
        {"Choose Pitch and Gate Device",
         [&] { CHECK(rig.chain.choose_pitch_gate_device(rig.select_track(midi)).empty()); }},
        {"Change Pitch Gate Output",
         [&] {
             CHECK(rig.chain.set_pitch_gate_output(rig.select_track(midi), 0,
                                                   &PitchGateVoiceOutputs::velocity, "Pitch")
                       .empty());
         }},
        {"Change Voices",
         [&] { CHECK(rig.chain.set_pitch_gate_voices(rig.select_track(midi), 4).empty()); }},
        {"Change Voice Allocation",
         [&] {
             CHECK(rig.chain
                       .set_voice_allocation(rig.select_track(midi),
                                             evenflow::engine::VoiceAllocation::lowest)
                       .empty());
         }},
        {"Change Transpose",
         [&] {
             const auto target = rig.select_track(midi);
             gesture_drag([&](Gesture drag) {
                 for (double semitones = 1.0; semitones <= 5.0; semitones += 1.0) {
                     CHECK(rig.chain
                               .set_pitch_gate_setting(target, PitchGateSetting::transpose,
                                                       semitones, drag)
                               .empty());
                 }
             });
         }},
        {"Change Gate Level",
         [&] {
             CHECK(rig.chain
                       .set_pitch_gate_setting(rig.select_track(midi), PitchGateSetting::gate_volts,
                                               7.0)
                       .empty());
         }},
        {"Remove Pitch and Gate Device",
         [&] { CHECK(rig.chain.remove_pitch_gate_device(rig.select_track(midi)).empty()); }},
        // The Project's own settings.
        {"Change Tempo",
         [&] {
             gesture_drag([&](Gesture drag) {
                 for (double bpm = 121.0; bpm <= 130.0; bpm += 1.0) {
                     rig.session.set_tempo(Tempo::from_bpm(bpm), drag);
                 }
             });
         }},
        {"Change Time Signature",
         [&] { rig.session.set_time_signature(TimeSignature{.numerator = 7, .denominator = 8}); }},
        // Deletions.
        {"Delete Clip", [&] { rig.grid().remove_clip(rig.at(audio), 4); }},
        {"Delete Scene", [&] { rig.grid().remove_scene(rig.grid().scene_count() - 1); }},
        {"Duplicate Track", [&] { (void)rig.grid().duplicate_track(rig.at(audio)); }},
        {"Delete Track", [&] { rig.grid().remove_track(rig.at(spare)); }},
    };
    REQUIRE(edits.size() >= 50);

    std::vector<std::string> documents{start};
    for (std::size_t n = 0; n < edits.size(); ++n) {
        INFO("edit " << n << ": " << edits[n].first);
        edits[n].second();
        REQUIRE(rig.history().size() == n + 1);
        CHECK(rig.history().undo_name() == edits[n].first);
        documents.push_back(rig.document());
        CHECK(documents.back() != documents[n]);
    }
    const std::string end = rig.document();

    for (std::size_t n = edits.size(); n > 0; --n) {
        INFO("undoing edit " << n - 1 << ": " << edits[n - 1].first);
        REQUIRE(rig.session.undo());
        CHECK(rig.document() == documents[n - 1]);
    }
    CHECK(rig.document() == start);
    CHECK_FALSE(rig.session.undo());

    for (std::size_t n = 0; n < edits.size(); ++n) {
        REQUIRE(rig.session.redo());
        CHECK(rig.document() == documents[n + 1]);
    }
    CHECK(rig.document() == end);
    CHECK_FALSE(rig.session.redo());
}

TEST_CASE("A drag of a slider is one undo step, undone to where the drag started",
          "[app][PRJ-30][UI-21]")
{
    Rig rig;
    const std::size_t audio = 0;
    const TrackId track = rig.grid().track_id(audio);
    REQUIRE(rig.grid().import_file(audio, 0, rig.wav("tone.wav")).empty());
    const auto clip = rig.select_clip(track, 0);
    REQUIRE(rig.chain.add_cv_level_device(rig.select_track(track)).empty());
    const DeviceId cv = rig.chain.view().cv_devices.at(0).id;
    const auto chain = rig.chain.view().target;
    const std::size_t before = rig.history().size();
    const std::string document = rig.document();

    const auto one_step = [&](const std::string& name, const std::function<void(Gesture)>& drag) {
        INFO(name);
        const std::size_t steps = rig.history().size();
        const std::string was = rig.document();
        drag(Gesture::start());
        CHECK(rig.history().size() == steps + 1);
        CHECK(rig.history().undo_name() == name);
        REQUIRE(rig.session.undo());
        CHECK(rig.document() == was);
        REQUIRE(rig.session.redo());
    };
    one_step("Change Volume", [&](Gesture g) {
        for (int n = 1; n <= 40; ++n) {
            rig.mixer().set_volume_db(audio, -0.5 * n, g);
        }
    });
    one_step("Change Pan", [&](Gesture g) {
        for (int n = 1; n <= 40; ++n) {
            rig.mixer().set_pan(audio, 0.02 * n, g);
        }
    });
    one_step("Change Main Volume", [&](Gesture g) {
        for (int n = 1; n <= 40; ++n) {
            rig.mixer().set_main_volume_db(-0.25 * n, g);
        }
    });
    one_step("Change Clip Gain", [&](Gesture g) {
        for (int n = 1; n <= 40; ++n) {
            CHECK(rig.clips.set_gain_db(clip, 0.5 * n, g).empty());
        }
    });
    one_step("Change CV Level", [&](Gesture g) {
        for (int n = 1; n <= 40; ++n) {
            CHECK(rig.chain.set_cv_level(chain, cv, 0.1 * n, g).empty());
        }
    });
    one_step("Change Tempo", [&](Gesture g) {
        for (int n = 1; n <= 40; ++n) {
            rig.session.set_tempo(Tempo::from_bpm(120.0 + n), g);
        }
    });
    CHECK(rig.history().size() == before + 6);

    // Two drags of the same slider are two steps.
    rig.mixer().set_volume_db(audio, -3.0, Gesture::start());
    rig.mixer().set_volume_db(audio, -4.0, Gesture::start());
    CHECK(rig.history().size() == before + 8);
    // And a typed value, without a gesture, is one step too.
    rig.mixer().set_volume_db(audio, -5.0);
    CHECK(rig.history().size() == before + 9);

    while (rig.history().size() > before && rig.history().position() > before) {
        REQUIRE(rig.session.undo());
    }
    CHECK(rig.document() == document);
}

TEST_CASE("Undoing back to the saved document leaves nothing unsaved, and autosave agrees",
          "[app][PRJ-30][PRJ-20][UI-20]")
{
    Rig rig;
    const std::filesystem::path folder = rig.elsewhere.path() / "Song";
    rig.session.save_as(folder);
    // A recovery copy counts only if it is newer than the saved document, and
    // the file system's clock is coarse: a copy written in the same tick
    // would look no newer.
    std::filesystem::last_write_time(folder / "project.json",
                                     std::filesystem::file_time_type::clock::now()
                                         - std::chrono::seconds(30));
    REQUIRE_FALSE(rig.session.has_unsaved_changes());
    CHECK(rig.history().saved_position() == 0u);

    rig.grid().rename_track(0, "Drums");
    rig.grid().add_audio_track();
    CHECK(rig.session.has_unsaved_changes());
    REQUIRE(rig.session.undo());
    REQUIRE(rig.session.undo());
    CHECK_FALSE(rig.session.has_unsaved_changes());

    // Nothing to autosave: the document is the saved one.
    rig.now += 61s;
    rig.session.poll_autosave();
    rig.session.finish_autosave();
    CHECK_FALSE(ProjectSession::has_recovery(folder));

    REQUIRE(rig.session.redo());
    CHECK(rig.session.has_unsaved_changes());
    rig.now += 61s;
    rig.session.poll_autosave();
    rig.session.finish_autosave();
    CHECK(ProjectSession::has_recovery(folder));

    // Saving marks the step; undoing from it is a change again.
    rig.session.save();
    rig.session.finish_autosave();
    CHECK(rig.history().saved_position() == 1u);
    CHECK_FALSE(rig.session.has_unsaved_changes());
    REQUIRE(rig.session.undo());
    CHECK(rig.session.has_unsaved_changes());
    REQUIRE(rig.session.redo());
    CHECK_FALSE(rig.session.has_unsaved_changes());
}

TEST_CASE("The history starts empty for a new or opened Project", "[app][PRJ-31]")
{
    Rig rig;
    CHECK(rig.history().size() == 0);
    rig.grid().rename_track(0, "Drums");
    const std::filesystem::path folder = rig.elsewhere.path() / "Song";
    rig.session.save_as(folder);
    CHECK(rig.history().size() == 1); // a save is not an edit, and keeps the history
    rig.session.open(folder);
    CHECK(rig.history().size() == 0);
    CHECK_FALSE(rig.session.undo());
    CHECK(rig.history().saved_position() == 0u);
}

TEST_CASE("An undo hands the engine the Project: a clip still in it plays on, one taken away stops",
          "[app][PRJ-30][RT-2]")
{
    Rig rig;
    rig.session.project().set_launch_quantization(LaunchQuantization::none());
    REQUIRE(rig.grid().import_file(0, 0, rig.wav("a.wav")).empty());
    const std::uint64_t generation = rig.session.generation();
    OfflineRenderer renderer(rig.engine, stereo);
    rig.grid().launch(0, 0);
    (void)renderer.render(256);
    REQUIRE(rig.grid().slot(0, 0).playing);

    // An edit elsewhere, undone and redone: the clip plays through both.
    rig.grid().rename_track(0, "Drums");
    rig.session.set_tempo(Tempo::from_bpm(90.0));
    (void)renderer.render(256);
    CHECK(rig.engine.transport().state().tempo == Tempo::from_bpm(90.0));
    // The Transport plays the tempo the undo brings back.
    REQUIRE(rig.session.undo());
    (void)renderer.render(256);
    CHECK(rig.engine.transport().state().tempo == Tempo{});
    CHECK(rig.grid().slot(0, 0).playing);
    CHECK(rig.grid().track_name(0) == "Drums");
    REQUIRE(rig.session.undo());
    (void)renderer.render(256);
    CHECK(rig.grid().slot(0, 0).playing);
    CHECK(rig.grid().track_name(0) == "Audio 1");
    // Undo is not a new Project: targets kept across it stay good.
    CHECK(rig.session.generation() == generation);

    // Undoing the import takes the playing clip away: it stops.
    REQUIRE(rig.session.undo());
    CHECK_FALSE(rig.grid().slot(0, 0).filled);
    (void)renderer.render(48000);
    CHECK_FALSE(rig.grid().slot(0, 0).playing);
    // Brought back, it is the same clip, and does not start by itself.
    REQUIRE(rig.session.redo());
    (void)renderer.render(256);
    CHECK(rig.grid().slot(0, 0).filled);
    CHECK_FALSE(rig.grid().slot(0, 0).playing);
}

TEST_CASE("A field open across an undo edits the clip it was opened for, or nothing",
          "[app][PRJ-30][UI-4]")
{
    Rig rig;
    REQUIRE(rig.grid().import_file(0, 0, rig.wav("a.wav")).empty());
    const TrackId track = rig.grid().track_id(0);
    const auto target = rig.select_clip(track, 0);

    // The clip is renamed, and the rename undone, while the field is open.
    REQUIRE(rig.clips.set_name(target, "One").empty());
    REQUIRE(rig.session.undo());
    CHECK(rig.clips.set_name(target, "Two").empty());
    CHECK(rig.session.project().tracks()[0].slots[0].clip->name == "Two");

    // An undo takes the clip away; a new clip in its Slot is not it.
    REQUIRE(rig.session.undo()); // "Two"
    REQUIRE(rig.session.undo()); // the import
    REQUIRE(rig.grid().import_file(0, 0, rig.wav("b.wav")).empty());
    CHECK_FALSE(rig.clips.set_name(target, "Three").empty());
    CHECK(rig.session.project().tracks()[0].slots[0].clip->name == "b");
}
