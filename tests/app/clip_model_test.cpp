// SPDX-License-Identifier: AGPL-3.0-or-later

// The selected clip's properties in the detail area (UI-4, AUD-40 to AUD-48,
// MID-10) and what each edit does to the Project and the sound.

#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/timeline_editor.hpp>
#include <evenflow/app/timeline_model.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::copy_to_timeline;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using Field = ClipModel::Field;
using Catch::Approx;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
// Two bars of 4/4 at the default 120 BPM.
constexpr std::size_t file_frames = 4 * 48000;

struct Rig {
    TempFolder scratch;
    TempFolder cache;
    TempFolder sources;
    TempFolder elsewhere;
    Engine engine;
    std::chrono::steady_clock::time_point now{};
    ProjectSession session{engine, scratch.path() / "Untitled",
                           MediaServices{.cache = std::make_shared<DecodeCache>(cache.path()),
                                         .worker = nullptr},
                           [this] { return now; }};
    GroovesModel grooves{session, engine};
    ClipModel clips{session, grooves};
    std::size_t midi_track = 0;

    // Audio Track 0 holds a two-bar file in Scene 0; a MIDI Track, a one-bar
    // clip in Scene 0.
    Rig()
    {
        session.project().set_launch_quantization(LaunchQuantization::none());
        const auto file = sources.write(
            "tone.wav", float_wav_file(48000, {std::vector<float>(file_frames, 0.5f)}));
        REQUIRE(session.grid().import_file(0, 0, file).empty());
        midi_track = session.grid().add_midi_track();
        REQUIRE(session.grid().create_midi_clip(midi_track, 0).empty());
        session.save_as(elsewhere.path() / "Baseline");
        REQUIRE_FALSE(session.has_unsaved_changes());
    }

    ClipModel::Target select_audio()
    {
        session.grid().select_slot(0, 0);
        return clips.view().target;
    }
    ClipModel::Target select_midi()
    {
        session.grid().select_slot(midi_track, 0);
        return clips.view().target;
    }
    const AudioClip& audio() { return *session.project().tracks().at(0).slots.at(0).clip.audio(); }
    const MidiClip& midi()
    {
        return *session.project().tracks().at(midi_track).slots.at(0).clip.midi();
    }
    // The document, to see whether anything changed.
    [[nodiscard]] bool changed() const { return session.has_unsaved_changes(); }
};

} // namespace

TEST_CASE("The detail area shows the selected clip and nothing else", "[app][UI-4]")
{
    Rig rig;
    CHECK_FALSE(rig.clips.view().shown);
    rig.session.grid().select_track(0);
    CHECK_FALSE(rig.clips.view().shown);
    rig.session.grid().select_slot(0, 1); // empty
    CHECK_FALSE(rig.clips.view().shown);

    (void)rig.select_audio();
    auto view = rig.clips.view();
    REQUIRE(view.shown);
    CHECK_FALSE(view.midi);
    CHECK(view.name == "tone");
    CHECK(view.stretch);
    CHECK(view.loop);
    CHECK(view.can_loop);
    CHECK(view.start == "1.1");
    CHECK(view.end == "3.1");
    CHECK(view.loop_start == "1.1");
    CHECK(view.loop_length == "2 bars");
    CHECK(view.overview != nullptr);
    CHECK(view.markers.start == Approx(0.0));
    CHECK(view.markers.end == Approx(1.0));

    (void)rig.select_midi();
    view = rig.clips.view();
    REQUIRE(view.shown);
    CHECK(view.midi);
    CHECK(view.end == "2.1");
    CHECK(view.overview == nullptr);
}

TEST_CASE("Every property of an audio clip can be changed, as an unsaved change",
          "[app][UI-4][AUD-40][AUD-41][AUD-42][AUD-44][AUD-45][AUD-46][AUD-47]")
{
    Rig rig;
    const auto target = rig.select_audio();
    const auto& clip = rig.audio();
    std::string message = "not set";

    SECTION("start")
    {
        message = rig.clips.set_position(target, Field::start, "1.2");
        CHECK(clip.start_tick == ticks_per_quarter_note);
        CHECK(rig.clips.view().start == "1.2");
        CHECK(rig.clips.view().markers.start == Approx(0.125));
    }
    SECTION("end")
    {
        message = rig.clips.set_position(target, Field::end, "2.1");
        CHECK(clip.end_tick == 4 * ticks_per_quarter_note);
        CHECK(rig.clips.view().end == "2.1");
        CHECK(rig.clips.view().markers.end == Approx(0.5));
    }
    SECTION("loop off")
    {
        message = rig.clips.set_loop(target, false);
        CHECK_FALSE(clip.loop);
    }
    SECTION("loop start")
    {
        message = rig.clips.set_position(target, Field::loop_start, "2.1");
        CHECK(clip.loop_start == 4 * ticks_per_quarter_note);
        CHECK(rig.clips.view().markers.loop_start == Approx(0.5));
    }
    SECTION("loop length")
    {
        message = rig.clips.set_position(target, Field::loop_length, "1 bar");
        CHECK(clip.loop_length == 4 * ticks_per_quarter_note);
        CHECK(rig.clips.view().markers.loop_end == Approx(0.5));
    }
    SECTION("gain")
    {
        message = rig.clips.set_gain_db(target, -6.0);
        CHECK(clip.gain_db == -6.0);
    }
    SECTION("declick")
    {
        message = rig.clips.set_declick(target, false);
        CHECK_FALSE(clip.declick);
    }
    SECTION("active")
    {
        message = rig.clips.set_active(target, false);
        CHECK_FALSE(clip.active);
    }
    SECTION("name")
    {
        message = rig.clips.set_name(target, "Verse");
        CHECK(clip.name == "Verse");
        CHECK(clip.file.filename() == "tone.wav");
    }
    SECTION("colour")
    {
        message = rig.clips.set_colour(target, Colour{1, 2, 3});
        CHECK(clip.colour == Colour{1, 2, 3});
    }
    SECTION("time signature")
    {
        message = rig.clips.set_time_signature(target, TimeSignature{3, 4});
        CHECK(clip.time_signature == TimeSignature{3, 4});
        // The positions are read in it: eight beats are two bars and two.
        CHECK(rig.clips.view().end == "3.3");
    }
    SECTION("launch quantization")
    {
        message = rig.clips.set_launch_quantization(target, LaunchQuantization::none());
        CHECK(clip.launch_quantization == LaunchQuantization::none());
    }
    SECTION("Legato")
    {
        message = rig.clips.set_legato(target, true);
        CHECK(clip.legato);
        CHECK(rig.clips.view().legato);
    }
    SECTION("launch mode")
    {
        message = rig.clips.set_launch_mode(target, evenflow::engine::LaunchMode::gate);
        CHECK(clip.launch_mode == evenflow::engine::LaunchMode::gate);
        CHECK(rig.clips.view().launch_mode == evenflow::engine::LaunchMode::gate);
    }
    SECTION("Stretch mode")
    {
        // New clips are in Smooth (AUD-31).
        CHECK(clip.stretch_mode == StretchMode::high_quality);
        message = rig.clips.set_stretch_mode(target, StretchMode::repitch);
        CHECK(clip.stretch_mode == StretchMode::repitch);
    }
    SECTION("Stretch")
    {
        message = rig.clips.set_stretch(target, false);
        CHECK_FALSE(clip.stretch);
    }
    CHECK(message.empty());
    CHECK(rig.changed());
}

TEST_CASE("Every property of a MIDI clip can be changed, as an unsaved change",
          "[app][UI-4][MID-10]")
{
    Rig rig;
    const auto target = rig.select_midi();
    const auto& clip = rig.midi();
    std::string message = "not set";

    SECTION("start")
    {
        message = rig.clips.set_position(target, Field::start, "1.2");
        CHECK(clip.start == ticks_per_quarter_note);
    }
    SECTION("end")
    {
        message = rig.clips.set_position(target, Field::end, "1.3");
        CHECK(clip.end == 2 * ticks_per_quarter_note);
        CHECK(clip.length == 4 * ticks_per_quarter_note);
    }
    SECTION("loop off")
    {
        message = rig.clips.set_loop(target, false);
        CHECK_FALSE(clip.loop);
    }
    SECTION("loop start")
    {
        message = rig.clips.set_position(target, Field::loop_start, "1.2");
        CHECK(clip.loop_start == ticks_per_quarter_note);
    }
    SECTION("loop length")
    {
        message = rig.clips.set_position(target, Field::loop_length, "2 beats");
        CHECK(clip.loop_length == 2 * ticks_per_quarter_note);
    }
    SECTION("active")
    {
        message = rig.clips.set_active(target, false);
        CHECK_FALSE(clip.active);
    }
    SECTION("name")
    {
        message = rig.clips.set_name(target, "Riff");
        CHECK(clip.name == "Riff");
    }
    SECTION("colour")
    {
        message = rig.clips.set_colour(target, Colour{1, 2, 3});
        CHECK(clip.colour == Colour{1, 2, 3});
    }
    SECTION("time signature")
    {
        message = rig.clips.set_time_signature(target, TimeSignature{3, 4});
        CHECK(clip.time_signature == TimeSignature{3, 4});
    }
    SECTION("launch quantization")
    {
        message = rig.clips.set_launch_quantization(target, LaunchQuantization::none());
        CHECK(clip.launch_quantization == LaunchQuantization::none());
    }
    CHECK(message.empty());
    CHECK(rig.changed());
}

TEST_CASE("A MIDI clip grows when its end is put past it", "[app][MID-10]")
{
    Rig rig;
    const auto target = rig.select_midi();
    CHECK(rig.clips.set_position(target, Field::end, "5.1").empty());
    CHECK(rig.midi().length == 16 * ticks_per_quarter_note);
    CHECK(rig.clips.view().end == "5.1");
    CHECK(rig.clips.view().loop_length == "4 bars");

    // But not to a length nobody means.
    CHECK_FALSE(rig.clips.set_position(target, Field::end, "99999999.1").empty());
    CHECK(rig.midi().length == 16 * ticks_per_quarter_note);
}

TEST_CASE("An edit that makes no sense is refused with a message and changes nothing",
          "[app][AUD-40][AUD-41][UI-22]")
{
    Rig rig;
    const bool midi = GENERATE(false, true);
    const auto target = midi ? rig.select_midi() : rig.select_audio();
    CAPTURE(midi);

    CHECK_FALSE(rig.clips.set_position(target, Field::start, "9.1").empty()); // past the end
    CHECK_FALSE(rig.clips.set_position(target, Field::end, "1.1").empty());   // at the start
    CHECK_FALSE(rig.clips.set_position(target, Field::loop_start, "9.1").empty());
    CHECK_FALSE(rig.clips.set_position(target, Field::loop_length, "0").empty());
    for (const auto field : {Field::start, Field::end, Field::loop_start, Field::loop_length}) {
        CHECK_FALSE(rig.clips.set_position(target, field, "rhubarb").empty());
    }
    CHECK(rig.clips.set_name(target, "").empty()); // it keeps its name
    if (midi) {
        CHECK_FALSE(rig.clips.set_stretch(target, false).empty());
        CHECK_FALSE(rig.clips.set_declick(target, false).empty());
        CHECK_FALSE(rig.clips.set_gain_db(target, 0.0).empty());
        CHECK_FALSE(rig.clips.set_stretch_mode(target, StretchMode::repitch).empty());
    }
    CHECK_FALSE(rig.changed());
}

TEST_CASE("Moving the end before the loop puts the loop back inside the clip", "[app][AUD-41]")
{
    Rig rig;
    const bool midi = GENERATE(false, true);
    const auto target = midi ? rig.select_midi() : rig.select_audio();
    CAPTURE(midi);
    REQUIRE(rig.clips.set_position(target, Field::loop_start, "1.4").empty());
    REQUIRE(rig.clips.set_position(target, Field::end, "1.3").empty());
    const auto view = rig.clips.view();
    CHECK(view.end == "1.3");
    CHECK(view.loop_start == "1.1");
    CHECK(view.loop_length == "2 beats");
}

TEST_CASE("A stretched clip of a file that is a little short can end on the bar", "[app][AUD-40]")
{
    Rig rig;
    const auto target = rig.select_audio();
    // As fitted, the file ends on bar 3; seen in 7/4 that is inside bar 2.
    REQUIRE(rig.clips.set_time_signature(target, TimeSignature{7, 4}).empty());
    CHECK(rig.clips.view().end == "2.2");
    CHECK(rig.clips.set_position(target, Field::end, "9.1").empty());
    CHECK(rig.clips.view().end == "3.1");
    CHECK(rig.clips.view().loop_length == "2 bars");
    // Back to where the file ends is no end of its own.
    CHECK(rig.clips.set_position(target, Field::end, "2.2").empty());
    CHECK_FALSE(rig.audio().end_tick);
}

TEST_CASE("Positions in an unstretched clip are in seconds, and it cannot loop",
          "[app][AUD-11][AUD-12]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.clips.set_position(target, Field::start, "1.2").empty());
    REQUIRE(rig.clips.set_stretch(target, false).empty());

    auto view = rig.clips.view();
    CHECK_FALSE(view.can_loop);
    CHECK_FALSE(view.loop);
    CHECK(view.start == "0.000 s");
    CHECK(view.end == "4.000 s");
    CHECK(rig.clips.set_position(target, Field::start, "1").empty());
    CHECK(rig.clips.set_position(target, Field::end, "0:03").empty());
    CHECK(rig.audio().start == 48000);
    CHECK(rig.audio().end == 3 * 48000);
    view = rig.clips.view();
    CHECK(view.markers.start == Approx(0.25));
    CHECK(view.markers.end == Approx(0.75));
    // Past the file is the file's end, which is no end of its own.
    CHECK(rig.clips.set_position(target, Field::end, "99").empty());
    CHECK_FALSE(rig.audio().end);

    CHECK_FALSE(rig.clips.set_loop(target, true).empty());
    CHECK_FALSE(rig.clips.set_position(target, Field::loop_start, "1.1").empty());
    CHECK_FALSE(rig.audio().loop);

    // Stretch back on: the musical start it had.
    REQUIRE(rig.clips.set_stretch(target, true).empty());
    CHECK(rig.clips.view().start == "1.2");
}

TEST_CASE("With Stretch off an imported file plays once, at its own speed", "[app][AUD-10][AUD-12]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.clips.set_stretch(target, false).empty());
    rig.engine.transport().set_tempo(Tempo::from_bpm(60.0)); // stretched, it would last 8 s

    OfflineRenderer renderer(rig.engine, stereo);
    REQUIRE(rig.engine.launch_clip(rig.session.grid().track_id(0), rig.audio().id));
    const auto played = renderer.render(3 * file_frames);
    const auto& left = played[0];
    const auto heard = static_cast<std::size_t>(
        std::ranges::count_if(left, [](float sample) { return sample != 0.0f; }));
    CHECK(heard == file_frames);
    CHECK(left[file_frames - 1] != 0.0f);
    CHECK(left[file_frames] == 0.0f);
}

TEST_CASE("The gain slider reaches a playing clip smoothly and without an update a move",
          "[app][AUD-42][AUD-48]")
{
    Rig rig;
    const auto target = rig.select_audio();
    OfflineRenderer renderer(rig.engine, stereo);
    REQUIRE(rig.engine.launch_clip(rig.session.grid().track_id(0), rig.audio().id));
    const float full = renderer.render(4800)[0].back();
    REQUIRE(full > 0.1f);
    const auto heard = [&] { return renderer.render(4800)[0].back() / full; };

    // The first move is heard at once, the import being a while ago.
    rig.now += ClipModel::gain_interval;
    CHECK(rig.clips.set_gain_db(target, -6.0).empty());
    CHECK(heard() == Approx(0.501).margin(0.001));
    // Those just after are in the Project but held back from the engine...
    rig.now += ClipModel::gain_interval / 2;
    CHECK(rig.clips.set_gain_db(target, -12.0).empty());
    CHECK(rig.clips.set_gain_db(target, -20.0).empty());
    CHECK(rig.audio().gain_db == -20.0);
    rig.session.editor().poll();
    CHECK(heard() == Approx(0.501).margin(0.001));
    // ...until the interval is over, and the last of them is never lost.
    rig.now += ClipModel::gain_interval;
    rig.session.editor().poll();
    CHECK(heard() == Approx(0.1).margin(0.001));
}

TEST_CASE("A gain drag waits its own interval after a transpose drag", "[app][AUD-42][AUD-43]")
{
    Rig rig;
    const auto target = rig.select_audio();
    OfflineRenderer renderer(rig.engine, stereo);
    REQUIRE(rig.engine.launch_clip(rig.session.grid().track_id(0), rig.audio().id));
    const float full = renderer.render(4800)[0].back();
    REQUIRE(full > 0.1f);
    const auto heard = [&] { return renderer.render(4800)[0].back() / full; };

    // A transpose drag there and back, which the engine has once it is still.
    const Gesture transpose = Gesture::start();
    REQUIRE(rig.clips.set_transpose(target, 1, transpose).empty());
    REQUIRE(rig.clips.set_transpose(target, 0, transpose).empty());
    rig.now += ClipModel::pitch_interval;
    rig.session.editor().poll();

    const Gesture gain = Gesture::start();
    rig.now += ClipModel::gain_interval;
    REQUIRE(rig.clips.set_gain_db(target, -6.0, gain).empty());
    CHECK(heard() == Approx(0.501).margin(0.001));
    rig.now += ClipModel::gain_interval / 2;
    REQUIRE(rig.clips.set_gain_db(target, -20.0, gain).empty());
    rig.session.editor().poll(); // too soon
    CHECK(heard() == Approx(0.501).margin(0.001));
    rig.now += ClipModel::gain_interval / 2;
    rig.session.editor().poll();
    CHECK(heard() == Approx(0.1).margin(0.001));
}

TEST_CASE("The gain slider runs from silence to +24 dB", "[app][AUD-42][UI-21]")
{
    const ControlModel control(ClipModel::gain_control());
    CHECK(control.spec().default_value == 0.0);
    CHECK(control.spec().max == 24.0);
    CHECK(std::isinf(ClipModel::gain_from_control(control.spec().min)));
    CHECK(ClipModel::gain_from_control(-3.0) == -3.0);
    CHECK(ClipModel::control_from_gain(-std::numeric_limits<double>::infinity())
          == control.spec().min);

    Rig rig;
    const auto target = rig.select_audio();
    // Beyond the top is the top.
    CHECK(rig.clips.set_gain_db(target, 99.0).empty());
    CHECK(rig.audio().gain_db == 24.0);
}

TEST_CASE("A setting goes to all the clips that are selected and can have it", "[app][UI-173]")
{
    Rig rig;
    GridModel& grid = rig.session.grid();
    REQUIRE(grid.duplicate_clip(0, 0) == 1);
    (void)rig.select_audio();
    REQUIRE(grid.select_all_clips()); // the two audio clips and the MIDI clip
    const auto target = rig.clips.view().target;
    CHECK(rig.clips.view().selected == 3);
    const auto copy = [&]() -> const AudioClip& {
        return *rig.session.project().tracks().at(0).slots.at(1).clip.audio();
    };
    const std::size_t steps = rig.session.history().position();

    CHECK(rig.clips.set_active(target, false).empty());
    CHECK_FALSE(rig.audio().active);
    CHECK_FALSE(copy().active);
    CHECK_FALSE(rig.midi().active);
    CHECK(rig.session.history().position() == steps + 1);
    // The MIDI clip has no gain, and is left as it is.
    CHECK(rig.clips.set_gain_db(target, -6.0).empty());
    CHECK(rig.audio().gain_db == -6.0);
    CHECK(copy().gain_db == -6.0);
    // Its name is its own.
    CHECK(rig.clips.set_name(target, "Kick").empty());
    CHECK(rig.audio().name == "Kick");
    CHECK(copy().name != "Kick");
    // What was begun for a clip that is not selected any more goes to that one alone.
    grid.select_slot(0, 1);
    CHECK(rig.clips.set_gain_db(target, -9.0).empty());
    CHECK(rig.audio().gain_db == -9.0);
    CHECK(copy().gain_db == -6.0);
}

TEST_CASE("An edit lands on the clip it was begun for, or nowhere", "[app][UI-4]")
{
    Rig rig;
    const auto target = rig.select_audio();

    SECTION("another clip is selected meanwhile")
    {
        (void)rig.select_midi();
        CHECK(rig.clips.set_name(target, "Verse").empty());
        CHECK(rig.audio().name == "Verse");
        CHECK(rig.midi().name == "MIDI clip");
    }
    SECTION("the clip moves")
    {
        REQUIRE(rig.session.grid().move_clip(0, 0, 0, 3).empty());
        CHECK(rig.clips.set_name(target, "Verse").empty());
        CHECK(rig.session.project().tracks().at(0).slots.at(3).clip->name == "Verse");
    }
    SECTION("the clip is deleted")
    {
        rig.session.grid().remove_clip(0, 0);
        rig.session.save();
        CHECK_FALSE(rig.clips.set_name(target, "Verse").empty());
        CHECK_FALSE(rig.clips.set_gain_db(target, 1.0).empty());
        CHECK_FALSE(rig.changed());
    }
    SECTION("its track is deleted")
    {
        rig.session.grid().remove_track(0);
        rig.session.save();
        CHECK_FALSE(rig.clips.set_position(target, Field::start, "1.2").empty());
        CHECK_FALSE(rig.changed());
    }
    SECTION("another Project is opened, with a clip of the same id")
    {
        rig.session.open(rig.elsewhere.path() / "Baseline");
        CHECK_FALSE(rig.clips.set_name(target, "Verse").empty());
        CHECK_FALSE(rig.clips.set_gain_db(target, 1.0).empty());
        CHECK_FALSE(rig.changed());
    }
}

TEST_CASE("The file chooser lists every format Evenflow imports", "[app][AUD-1]")
{
    const std::string patterns = ";" + audio_file_patterns() + ";";
    for (const char* extension :
         {"wav", "aif", "aiff", "flac", "ogg", "mp3", "WAV", "AIFF", "FLAC", "OGG", "MP3"}) {
        CHECK(patterns.find(";*." + std::string(extension) + ";") != std::string::npos);
    }
}

// ---- Anchors (AUD-22 to AUD-25) -------------------------------------------------

namespace {

// The Anchors of the rig's clip are (0, 0) and (the file's end, two bars).
constexpr Tick q = ticks_per_quarter_note;
constexpr Tick two_bars = 8 * q;

// Makes one edit and checks that it is one named undo step, which one undo
// takes back and one redo does again.
template <class Edit>
void check_one_undo_step(Rig& rig, const std::string& name, Edit&& edit)
{
    const std::vector<Anchor> before = rig.audio().anchors;
    const Tempo tempo_before = rig.audio().source_tempo;
    const std::size_t steps = rig.session.history().position();
    CHECK(edit().empty());
    const std::vector<Anchor> after = rig.audio().anchors;
    REQUIRE(rig.session.history().position() == steps + 1);
    CHECK(rig.session.history().undo_name() == name);
    REQUIRE(rig.session.undo());
    CHECK(rig.audio().anchors == before);
    CHECK(rig.audio().source_tempo == tempo_before);
    CHECK(rig.session.history().position() == steps);
    REQUIRE(rig.session.redo());
    CHECK(rig.audio().anchors == after);
}

} // namespace

TEST_CASE("The clip view shows the Anchors and the source tempo they imply",
          "[app][AUD-22][AUD-23]")
{
    Rig rig;
    (void)rig.select_audio();
    const auto view = rig.clips.view();
    REQUIRE(view.anchors.size() == 2);
    CHECK(view.anchors[0].position == Approx(0.0));
    CHECK(view.anchors[0].text == "1.1");
    CHECK(view.anchors[1].position == Approx(1.0));
    CHECK(view.anchors[1].text == "3.1");
    CHECK(view.source_tempo == "120.00");
    (void)rig.clips.set_stretch(view.target, false);
    CHECK(rig.clips.view().anchors.empty());
}

TEST_CASE("A point on the waveform is a position in the clip", "[app][AUD-22]")
{
    Rig rig;
    const auto target = rig.select_audio();
    CHECK(rig.clips.tick_at(target, 0.0) == 0);
    CHECK(rig.clips.tick_at(target, 0.5) == 4 * q);
    CHECK(rig.clips.tick_at(target, 1.0) == two_bars);
    CHECK(rig.clips.tick_at(target, 7.0) == two_bars); // clamped to the file
    (void)rig.clips.set_stretch(target, false);
    CHECK_FALSE(rig.clips.tick_at(target, 0.5).has_value());
}

TEST_CASE("The waveform's ruler has bars, and beats where there is room", "[app][UI-85][AUD-22]")
{
    Rig rig;
    const auto target = rig.select_audio();
    CHECK(rig.clips.position_text(target, 5 * q) == "2.2.1");
    CHECK(rig.clips.position_text(target, 5 * q - 1) == "2.2.1"); // as near as a frame
    CHECK(rig.clips.position_text(target, 5 * q + q / 2) == "2.2.3");
    using Marks = std::vector<ClipModel::RulerMark>;
    CHECK(rig.clips.ruler(target, 100) == Marks{{0.0, true, "1"}, {0.5, true, "2"}});
    const Marks beats = rig.clips.ruler(target, 800);
    REQUIRE(beats.size() == 8);
    CHECK(beats[1] == ClipModel::RulerMark{0.125, false, "1.2"});
    CHECK(beats[4] == ClipModel::RulerMark{0.5, true, "2"});
    // It follows the Anchors: the first bar now takes three quarters of the file.
    REQUIRE(rig.clips.add_anchor(target, 4 * q).empty());
    REQUIRE(rig.clips.slide_anchor(target, 1, file_frames * 3 / 4).empty());
    CHECK(rig.clips.ruler(target, 800)[4].position == Approx(0.75));
    CHECK(rig.clips.ruler(target, 60).size() == 1); // no room for both bars

    (void)rig.clips.set_stretch(target, false);
    const Marks seconds = rig.clips.ruler(target, 800);
    REQUIRE(seconds.size() == 4);
    CHECK(seconds[1] == ClipModel::RulerMark{0.25, true, "1 s"});
    CHECK(rig.clips.ruler(rig.select_midi(), 800).empty());
}

TEST_CASE("Zoomed, the ruler has the part in sight, with lines between the beats",
          "[app][UI-171][UI-172]")
{
    Rig rig;
    const auto target = rig.select_audio(); // two bars
    // The second quarter of the file, as wide as 800 points: a beat is 400 of them.
    const auto marks = rig.clips.ruler(target, 3200, ClipModel::Part{0.25, 0.5});
    REQUIRE(marks.size() == 8);
    CHECK(marks[0].position == Approx(0.25));
    CHECK(marks[0].label == "1.3");
    CHECK_FALSE(marks[0].major);
    CHECK(marks[1].position == Approx(0.25 + 0.125 / 4));
    CHECK(marks[1].label.empty());
    CHECK(marks[4].label == "1.4");
    // What is dragged snaps to the same lines, and to beats while it is not zoomed.
    CHECK(rig.clips.snap_step(target, 3200) == q / 4);
    CHECK(rig.clips.snap_step(target, 1) == q);
    CHECK(rig.clips.beat_near(target, 0.27) == Approx(0.25));
    CHECK(rig.clips.beat_near(target, 0.27, 3200) == Approx(0.25 + 0.125 / 4));
    CHECK(rig.clips.place_at(target, 0.25) == 2 * q);

    (void)rig.clips.set_stretch(target, false); // four seconds
    const auto seconds = rig.clips.ruler(target, 3200, ClipModel::Part{0.25, 0.5});
    REQUIRE(seconds.size() == 10);
    CHECK(seconds[0].label == "1 s");
    CHECK(seconds[1].label == "1.1 s");
    CHECK(rig.clips.snap_step(target, 3200) == 0);
    CHECK(rig.clips.place_at(target, 0.25) == static_cast<std::int64_t>(file_frames / 4));
}

TEST_CASE("The start, the end and the loop are dragged, each as one undo step",
          "[app][UI-172][AUD-40][AUD-41][MID-10]")
{
    Rig rig;
    using clip_region::Edge;
    const bool midi = GENERATE(false, true);
    const auto target = midi ? rig.select_midi() : rig.select_audio();
    const auto whole = rig.clips.region(target);
    REQUIRE(whole);
    const Tick u = whole->limit / 8; // a beat, or half of one
    const std::size_t steps = rig.session.editor().history().position();

    const auto drag = [&](Edge edge, std::initializer_list<Tick> to) {
        const auto from = rig.clips.region(target);
        const auto gesture = Gesture::start();
        for (const Tick tick : to) {
            CHECK(rig.clips.drag_edge(target, *from, edge, tick, u, gesture).empty());
        }
        return *rig.clips.region(target);
    };
    CHECK(drag(Edge::start, {2 * u, 4 * u, u}).start == u);
    CHECK(rig.session.editor().history().position() == steps + 1);
    CHECK(drag(Edge::end, {6 * u}).end_or_limit() == 6 * u);
    CHECK(drag(Edge::loop_start, {2 * u}).loop_begin() == 2 * u);
    CHECK(rig.clips.region(target)->loop_span() == 4 * u);
    CHECK(drag(Edge::loop_end, {100 * u, 4 * u}).loop_span() == 2 * u);
    CHECK(drag(Edge::loop, {3 * u}).loop_begin() == 3 * u);
    CHECK(rig.clips.region(target)->loop_span() == 2 * u);
    // Dragged over the loop and back, the start leaves it as it was.
    const clip_region::Region before = *rig.clips.region(target);
    CHECK(drag(Edge::start, {5 * u, u}) == before);

    for (std::size_t n = rig.session.editor().history().position(); n > steps; --n) {
        rig.session.editor().undo();
    }
    CHECK(*rig.clips.region(target) == *whole);
}

TEST_CASE("Where a clip plays is shown on its waveform", "[app][UI-85]")
{
    Rig rig;
    (void)rig.select_audio();
    CHECK_FALSE(rig.clips.view().playing.has_value());
    OfflineRenderer renderer(rig.engine, stereo);
    rig.session.grid().launch(0, 0);
    (void)renderer.render(48000);
    REQUIRE(rig.clips.view().playing.has_value());
    CHECK(*rig.clips.view().playing == Approx(0.25).margin(0.01));
}

TEST_CASE("An Anchor can be added where the audio is, moved, slid and deleted",
          "[app][AUD-22]")
{
    Rig rig;
    const auto target = rig.select_audio();
    // Undo puts the Project back, so the clip is looked up each time.
    const auto clip = [&rig]() -> const AudioClip& { return rig.audio(); };
    REQUIRE(clip().anchors == std::vector<Anchor>{{0, 0}, {file_frames, two_bars}});

    SECTION("add")
    {
        check_one_undo_step(rig, "Add Anchor", [&] { return rig.clips.add_anchor(target, 4 * q); });
        // It pins the audio that was there, so nothing is heard to change.
        CHECK(clip().anchors == std::vector<Anchor>{{0, 0}, {96000, 4 * q}, {file_frames, two_bars}});
        CHECK(rig.clips.view().anchors.size() == 3);
        CHECK(rig.clips.view().anchors[1].position == Approx(0.5));
    }
    SECTION("an Anchor where there is one, or outside the audio, is refused")
    {
        CHECK_FALSE(rig.clips.add_anchor(target, 0).empty());
        CHECK_FALSE(rig.clips.add_anchor(target, two_bars).empty());
        CHECK_FALSE(rig.clips.add_anchor(target, 2 * two_bars).empty());
        CHECK_FALSE(rig.clips.add_anchor(target, -5).empty());
        CHECK(clip().anchors.size() == 2);
        CHECK_FALSE((rig.session.history().undo_name() == "Add Anchor"));
    }
    SECTION("move changes where the audio lands, not which audio")
    {
        REQUIRE(rig.clips.add_anchor(target, 4 * q).empty());
        check_one_undo_step(rig, "Move Anchor", [&] { return rig.clips.move_anchor(target, 1, 2 * q); });
        CHECK(clip().anchors[1] == Anchor{96000, 2 * q});
        // It cannot pass its neighbours.
        CHECK(rig.clips.move_anchor(target, 1, 100 * two_bars).empty());
        CHECK(clip().anchors[1].tick == two_bars - 1);
        CHECK(rig.clips.move_anchor(target, 1, -40).empty());
        CHECK(clip().anchors[1].tick == 1);
        CHECK(clip().anchors[1].sample == 96000);
    }
    SECTION("slide changes which audio, not where it lands")
    {
        REQUIRE(rig.clips.add_anchor(target, 4 * q).empty());
        check_one_undo_step(rig, "Slide Audio Under Anchor",
                            [&] { return rig.clips.slide_anchor(target, 1, 100000); });
        CHECK(clip().anchors[1] == Anchor{100000, 4 * q});
        CHECK(rig.clips.slide_anchor(target, 1, file_frames * 2).empty());
        CHECK(clip().anchors[1].sample == file_frames - 1);
    }
    SECTION("delete")
    {
        REQUIRE(rig.clips.add_anchor(target, 4 * q).empty());
        check_one_undo_step(rig, "Delete Anchor", [&] { return rig.clips.delete_anchor(target, 1); });
        CHECK(clip().anchors.size() == 2);
    }
    SECTION("the last Anchor stays, and keeps the speed the clip had")
    {
        check_one_undo_step(rig, "Delete Anchor", [&] { return rig.clips.delete_anchor(target, 1); });
        CHECK(clip().anchors == std::vector<Anchor>{{0, 0}});
        CHECK(clip().source_tempo == Tempo::from_bpm(120.0));
        CHECK_FALSE(rig.clips.delete_anchor(target, 0).empty());
        CHECK(clip().anchors.size() == 1);
        CHECK_FALSE(rig.clips.delete_anchor(target, 7).empty());
    }
    SECTION("an Anchor that is not there")
    {
        CHECK_FALSE(rig.clips.move_anchor(target, 5, 10).empty());
        CHECK_FALSE(rig.clips.slide_anchor(target, 5, 10).empty());
    }
}

TEST_CASE("Moving the last Anchor re-times the whole clip", "[app][AUD-22]")
{
    Rig rig;
    const auto target = rig.select_audio();
    // Undo puts the Project back, so the clip is looked up each time.
    const auto clip = [&rig]() -> const AudioClip& { return rig.audio(); };
    REQUIRE(rig.clips.move_anchor(target, 1, 2 * two_bars).empty());
    CHECK(clip().anchors == std::vector<Anchor>{{0, 0}, {file_frames, 2 * two_bars}});
    CHECK(clip().region_end_tick() == 2 * two_bars);
    CHECK(clip().implied_tempo() == Tempo::from_bpm(240.0));
    CHECK(rig.clips.view().end == "5.1");
    CHECK(rig.clips.view().source_tempo == "240.00");
}

TEST_CASE("A drag of an Anchor is one undo step", "[app][AUD-22]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.clips.add_anchor(target, 4 * q).empty());
    const std::size_t steps = rig.session.history().position();
    const Gesture drag = Gesture::start();
    for (Tick tick = 4 * q - 1000; tick > 4 * q - 4000; tick -= 1000) {
        REQUIRE(rig.clips.move_anchor(target, 1, tick, drag).empty());
    }
    CHECK(rig.session.history().position() == steps + 1);
    CHECK(rig.audio().anchors[1].tick == 4 * q - 3000);
    REQUIRE(rig.session.undo());
    CHECK(rig.audio().anchors[1].tick == 4 * q);
    // The engine has the last of the drag once it is polled.
    rig.now += std::chrono::seconds(1);
    rig.session.editor().poll();
}

TEST_CASE("Typing a source tempo re-stretches the clip", "[app][AUD-23]")
{
    Rig rig;
    const auto target = rig.select_audio();
    // Undo puts the Project back, so the clip is looked up each time.
    const auto clip = [&rig]() -> const AudioClip& { return rig.audio(); };

    SECTION("with two Anchors, the ticks they are at follow the tempo")
    {
        check_one_undo_step(rig, "Change Source Tempo",
                            [&] { return rig.clips.set_source_tempo(target, "60"); });
        CHECK(clip().anchors == std::vector<Anchor>{{0, 0}, {file_frames, two_bars / 2}});
        CHECK(clip().implied_tempo() == Tempo::from_bpm(60.0));
        CHECK(rig.clips.view().source_tempo == "60.00");
        CHECK(rig.clips.view().end == "2.1");
        // The region follows the audio.
        CHECK_FALSE(clip().end_tick.has_value());
    }
    SECTION("a region that was set follows the audio too")
    {
        REQUIRE(rig.clips.set_position(target, Field::end, "2.1").empty());
        REQUIRE(rig.clips.set_source_tempo(target, "240").empty());
        CHECK(clip().end_tick == 8 * q);
    }
    SECTION("with one Anchor, the clip's own tempo is set")
    {
        REQUIRE(rig.clips.delete_anchor(target, 1).empty());
        check_one_undo_step(rig, "Change Source Tempo",
                            [&] { return rig.clips.set_source_tempo(target, "90.5 BPM"); });
        CHECK(clip().source_tempo == Tempo::from_bpm(90.5));
        CHECK(rig.clips.view().source_tempo == "90.50");
    }
    SECTION("what is not a tempo changes nothing")
    {
        const std::size_t steps = rig.session.history().position();
        for (const char* text : {"", "fast", "-3", "19.99", "1000", "12 13", "nan"}) {
            INFO(text);
            CHECK_FALSE(rig.clips.set_source_tempo(target, text).empty());
        }
        CHECK(rig.session.history().position() == steps);
        CHECK(clip().implied_tempo() == Tempo::from_bpm(120.0));
    }
    SECTION("halve and double")
    {
        check_one_undo_step(rig, "Halve Source Tempo", [&] { return rig.clips.halve_source_tempo(target); });
        CHECK(clip().implied_tempo() == Tempo::from_bpm(60.0));
        REQUIRE(rig.session.undo());
        check_one_undo_step(rig, "Double Source Tempo", [&] { return rig.clips.double_source_tempo(target); });
        CHECK(clip().implied_tempo() == Tempo::from_bpm(240.0));
        // Out of what a tempo can be: refused.
        REQUIRE(rig.clips.set_source_tempo(target, "600").empty());
        CHECK_FALSE(rig.clips.double_source_tempo(target).empty());
        CHECK(clip().implied_tempo() == Tempo::from_bpm(600.0));
    }
}

TEST_CASE("Set downbeat here makes a point the clip's musical start", "[app][AUD-24]")
{
    Rig rig;
    const auto target = rig.select_audio();
    // Undo puts the Project back, so the clip is looked up each time.
    const auto clip = [&rig]() -> const AudioClip& { return rig.audio(); };

    SECTION("between Anchors")
    {
        check_one_undo_step(rig, "Set Downbeat", [&] { return rig.clips.set_downbeat(target, 2 * q); });
        // The audio that was at tick 2 * q is now at 0; the tempo is unchanged.
        CHECK(clip().anchors == std::vector<Anchor>{{48000, 0}, {file_frames, two_bars - 2 * q}});
        CHECK(clip().implied_tempo() == Tempo::from_bpm(120.0));
        CHECK(clip().start_tick == 0);
    }
    SECTION("on an Anchor")
    {
        REQUIRE(rig.clips.add_anchor(target, 4 * q).empty());
        REQUIRE(rig.clips.set_downbeat(target, 4 * q).empty());
        CHECK(clip().anchors == std::vector<Anchor>{{96000, 0}, {file_frames, two_bars - 4 * q}});
    }
    SECTION("past the last Anchor, one Anchor is left at the speed there")
    {
        REQUIRE(rig.clips.add_anchor(target, 4 * q).empty());
        REQUIRE(rig.clips.delete_anchor(target, 2).empty());
        REQUIRE(rig.clips.move_anchor(target, 1, 2 * q).empty()); // 60 BPM
        REQUIRE(rig.clips.set_downbeat(target, 3 * q).empty());
        REQUIRE(clip().anchors.size() == 1);
        CHECK(clip().anchors[0] == Anchor{144000, 0});
        CHECK(clip().source_tempo == Tempo::from_bpm(60.0));
    }
    SECTION("the region moves with it")
    {
        REQUIRE(rig.clips.set_position(target, Field::start, "1.2").empty());
        REQUIRE(rig.clips.set_position(target, Field::end, "2.1").empty());
        REQUIRE(rig.clips.set_downbeat(target, 2 * q).empty());
        CHECK(clip().start_tick == 0); // it was one beat in, and two have gone
        CHECK(clip().end_tick == 4 * q - 2 * q);
        CHECK(clip().loop_start.value_or(0) >= 0);
    }
    SECTION("not outside the audio, nor past the end of the clip")
    {
        CHECK_FALSE(rig.clips.set_downbeat(target, -1).empty());
        CHECK_FALSE(rig.clips.set_downbeat(target, two_bars + q).empty());
        REQUIRE(rig.clips.set_position(target, Field::end, "2.1").empty());
        CHECK_FALSE(rig.clips.set_downbeat(target, 6 * q).empty());
        CHECK(clip().anchors.size() == 2);
        CHECK(clip().anchors[0] == Anchor{0, 0});
    }
}

TEST_CASE("Fit to N bars replaces the Anchors with one at the start and one N bars later",
          "[app][AUD-25]")
{
    Rig rig;
    const auto target = rig.select_audio();
    // Undo puts the Project back, so the clip is looked up each time.
    const auto clip = [&rig]() -> const AudioClip& { return rig.audio(); };
    REQUIRE(rig.clips.add_anchor(target, 2 * q).empty());
    REQUIRE(rig.clips.move_anchor(target, 1, q).empty());

    check_one_undo_step(rig, "Fit to Bars", [&] { return rig.clips.fit_to_bars(target, 1); });
    CHECK(clip().anchors == std::vector<Anchor>{{0, 0}, {file_frames, 4 * q}});
    CHECK(clip().implied_tempo() == Tempo::from_bpm(60.0));
    CHECK(rig.clips.view().end == "2.1");

    REQUIRE(rig.clips.fit_to_bars(target, 4).empty());
    CHECK(clip().anchors.back().tick == 4 * 4 * q);
    CHECK(clip().implied_tempo() == Tempo::from_bpm(240.0));
    // Bars of the clip's time signature.
    REQUIRE(rig.clips.set_time_signature(target, TimeSignature{3, 4}).empty());
    REQUIRE(rig.clips.fit_to_bars(target, 2).empty());
    CHECK(clip().anchors.back().tick == 6 * q);

    CHECK_FALSE(rig.clips.fit_to_bars(target, 0).empty());
    CHECK_FALSE(rig.clips.fit_to_bars(target, 100000).empty()); // a tempo that cannot be
    CHECK(clip().anchors.back().tick == 6 * q);
}

TEST_CASE("Anchors are edited only on a stretched clip, and only while it is there",
          "[app][AUD-22][AUD-23][AUD-24][AUD-25]")
{
    Rig rig;
    const auto audio = rig.select_audio();
    const auto midi = rig.select_midi();
    CHECK_FALSE(rig.clips.add_anchor(midi, 480).empty());
    CHECK_FALSE(rig.clips.set_source_tempo(midi, "100").empty());
    CHECK_FALSE(rig.clips.fit_to_bars(midi, 2).empty());

    REQUIRE(rig.clips.set_stretch(audio, false).empty());
    const std::size_t steps = rig.session.history().position();
    CHECK_FALSE(rig.clips.add_anchor(audio, 480).empty());
    CHECK_FALSE(rig.clips.set_source_tempo(audio, "100").empty());
    CHECK_FALSE(rig.clips.set_downbeat(audio, 480).empty());
    CHECK(rig.session.history().position() == steps);

    REQUIRE(rig.clips.set_stretch(audio, true).empty());
    rig.session.grid().remove_clip(0, 0);
    CHECK_FALSE(rig.clips.add_anchor(audio, 480).empty());
    CHECK_FALSE(rig.clips.delete_anchor(audio, 0).empty());
}

TEST_CASE("Transpose, detune and formants are undoable edits of a clip in Smooth",
          "[app][AUD-30][AUD-43]")
{
    Rig rig;
    const auto target = rig.select_audio();
    // Undo puts the Project back, so the clip is looked up each time.
    const auto clip = [&rig]() -> const AudioClip& { return rig.audio(); };
    REQUIRE(rig.clips.set_stretch_mode(target, StretchMode::high_quality).empty());
    CHECK(rig.clips.view().can_transpose);

    SECTION("transpose")
    {
        check_one_undo_step(rig, "Change Transpose", [&] { return rig.clips.set_transpose(target, -7); });
        CHECK(clip().transpose == -7);
        CHECK(rig.clips.view().transpose == -7);
        CHECK(rig.changed());
    }
    SECTION("detune")
    {
        check_one_undo_step(rig, "Change Detune", [&] { return rig.clips.set_detune_cents(target, 12.5); });
        CHECK(clip().detune_cents == 12.5);
        CHECK(rig.clips.view().detune_cents == 12.5);
    }
    SECTION("formants")
    {
        check_one_undo_step(rig, "Preserve Formants",
                            [&] { return rig.clips.set_preserve_formants(target, true); });
        CHECK(clip().preserve_formants);
        CHECK(rig.clips.view().preserve_formants);
    }
    SECTION("values past the limits stop at them")
    {
        REQUIRE(rig.clips.set_transpose(target, 100).empty());
        CHECK(clip().transpose == 48);
        REQUIRE(rig.clips.set_transpose(target, -100).empty());
        CHECK(clip().transpose == -48);
        REQUIRE(rig.clips.set_detune_cents(target, 75.0).empty());
        CHECK(clip().detune_cents == 50.0);
        CHECK_FALSE(rig.clips.set_detune_cents(target, std::nan("")).empty());
        CHECK(clip().detune_cents == 50.0);
    }
    SECTION("a drag of the transpose is one undo step")
    {
        const std::size_t steps = rig.session.history().position();
        const Gesture drag = Gesture::start();
        for (int semitones = 1; semitones <= 5; ++semitones) {
            REQUIRE(rig.clips.set_transpose(target, semitones, drag).empty());
        }
        CHECK(rig.session.history().position() == steps + 1);
        CHECK(clip().transpose == 5);
        REQUIRE(rig.session.undo());
        CHECK(clip().transpose == 0);
        // The engine has the last of the drag once it is polled.
        rig.now += std::chrono::seconds(1);
        rig.session.editor().poll();
    }
}

TEST_CASE("Transpose is unavailable in Tape and in an unstretched clip", "[app][AUD-30][AUD-43]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.clips.set_stretch_mode(target, StretchMode::repitch).empty());
    CHECK_FALSE(rig.clips.view().can_transpose);
    CHECK_FALSE(rig.clips.set_transpose(target, 3).empty());
    CHECK_FALSE(rig.clips.set_detune_cents(target, 3.0).empty());
    CHECK(rig.audio().transpose == 0);
    CHECK(rig.audio().detune_cents == 0.0);

    REQUIRE(rig.clips.set_stretch_mode(target, StretchMode::high_quality).empty());
    REQUIRE(rig.clips.set_transpose(target, 3).empty());
    // Switching to Tape keeps the setting, which then does not sound; back
    // in Smooth it returns.
    REQUIRE(rig.clips.set_stretch_mode(target, StretchMode::repitch).empty());
    CHECK(rig.audio().transpose == 3);
    CHECK_FALSE(rig.clips.view().can_transpose);
    CHECK(rig.audio().sounding_pitch_scale() == 1.0);
    REQUIRE(rig.clips.set_stretch_mode(target, StretchMode::high_quality).empty());
    CHECK(rig.audio().sounding_pitch_scale() == Approx(std::exp2(3.0 / 12.0)));

    REQUIRE(rig.clips.set_stretch(target, false).empty());
    CHECK_FALSE(rig.clips.view().can_transpose);
    CHECK(rig.audio().sounding_pitch_scale() == 1.0);
    // Back to zero is always allowed.
    CHECK(rig.clips.set_transpose(target, 0).empty());
}

TEST_CASE("The transpose and detune sliders cover the ranges, in whole steps", "[app][AUD-43][UI-21]")
{
    ControlModel transpose(ClipModel::transpose_control());
    transpose.set_value(100.0);
    CHECK(transpose.value() == 48.0);
    CHECK(transpose.display() == "48 st");
    CHECK(transpose.set_text("-12 st"));
    CHECK(transpose.value() == -12.0);
    transpose.set_value(-100.0);
    CHECK(transpose.value() == -48.0);
    transpose.reset();
    CHECK(transpose.value() == 0.0);

    ControlModel detune(ClipModel::detune_control());
    detune.set_value(75.0);
    CHECK(detune.value() == 50.0);
    CHECK(detune.display() == "50 ct");
    detune.set_value(-75.0);
    CHECK(detune.value() == -50.0);
}

TEST_CASE("A clip moved while a field of it is typed in still gets the edit", "[app][UI-4][GRID-6]")
{
    Rig rig;
    const auto target = rig.select_midi();
    const std::size_t other = rig.session.grid().add_midi_track();
    REQUIRE(rig.session.grid().move_clip(rig.midi_track, 0, other, 3).empty());
    CHECK(rig.clips.set_name(target, "Riff").empty());
    CHECK(rig.clips.set_position(target, Field::end, "1.3").empty());
    const auto& moved = rig.session.project().tracks().at(other).slots.at(3).clip.midi();
    REQUIRE(moved);
    CHECK(moved->name == "Riff");
    CHECK(moved->end == 2 * evenflow::engine::ticks_per_quarter_note);
}

TEST_CASE("An audio clip is cropped to a part of its waveform", "[app][TED-8]")
{
    Rig rig;
    const auto target = rig.select_audio();
    // Two bars: a beat is an eighth of it.
    CHECK(rig.clips.beat_near(target, 0.30) == Approx(0.25));
    CHECK(rig.clips.crop(target, 0.75, 0.25).empty());
    CHECK(rig.clips.view().start == "1.3");
    CHECK(rig.clips.view().end == "2.3");
    CHECK(rig.clips.view().loop_start == "1.3");
    CHECK(rig.clips.crop(target, 0.5, 0.5) == "There is nothing of the clip there.");
    CHECK(rig.clips.view().start == "1.3");
    REQUIRE(rig.session.editor().undo());
    CHECK(rig.clips.view().start == "1.1");

    // One that is not stretched is cropped to the frame.
    REQUIRE(rig.clips.set_stretch(target, false).empty());
    CHECK(rig.clips.beat_near(target, 0.30) == Approx(0.30));
    CHECK(rig.clips.crop(target, 0.25, 0.75).empty());
    CHECK(rig.audio().start == file_frames / 4);
    CHECK(rig.audio().end == file_frames * 3 / 4);
}

namespace {

constexpr Tick bar = 4 * ticks_per_quarter_note;

// The two-bar file and the one-bar MIDI clip on the Timeline too, from bar 3.
struct PlacedRig : Rig {
    TimelineModel timeline{session.editor(), engine, session.grid()};
    TimelineEditor edits{session.editor(), session.grid(), timeline};
    TrackId sound = session.project().tracks().at(0).id;
    ClipId tone = copy_to_timeline(session.project(), audio().id, sound, 2 * bar);
    ClipId notes = copy_to_timeline(session.project(), midi().id,
                                    session.project().tracks().at(midi_track).id, 2 * bar);

    ClipModel::Target select(ClipId clip)
    {
        edits.select(clip);
        return clips.view().target;
    }
    const TimelineClip& on_timeline(ClipId clip)
    {
        return *session.project().find_clip(clip)->timeline;
    }
};

using Edge = ClipModel::Edge;

} // namespace

TEST_CASE("The clip selected last is shown, in a Slot or on the Timeline", "[app][UI-129]")
{
    PlacedRig rig;
    GridModel& grid = rig.session.grid();
    (void)rig.select_audio();
    REQUIRE_FALSE(rig.clips.view().on_timeline);

    (void)rig.select(rig.tone);
    auto view = rig.clips.view();
    REQUIRE(view.shown);
    CHECK(view.target.clip == rig.tone);
    REQUIRE(view.on_timeline);
    CHECK(view.on_timeline->position == "3.1");
    CHECK(view.on_timeline->length == "2 bars");
    CHECK(view.on_timeline->fade_in == "0");
    CHECK_FALSE(view.on_timeline->can_crossfade);
    CHECK(grid.selection().kind == GridModel::Selection::Kind::track);

    (void)rig.select(rig.notes);
    view = rig.clips.view();
    CHECK(view.midi);
    REQUIRE(view.on_timeline);
    CHECK(view.on_timeline->length == "1 bar");

    // Selecting anything of the Grid lets go of it.
    (void)rig.select_midi();
    CHECK_FALSE(rig.clips.view().on_timeline);
    CHECK(rig.edits.clips().empty());
    (void)rig.select(rig.notes);
    grid.select_track(0);
    CHECK_FALSE(rig.clips.view().shown);
}

TEST_CASE("Position, length and fades of a clip on the Timeline are typed",
          "[app][UI-129][TED-11]")
{
    PlacedRig rig;
    auto target = rig.select(rig.tone);
    ClipModel& clips = rig.clips;
    CHECK(clips.set_place(target, "5.2").empty());
    CHECK(rig.on_timeline(rig.tone).position == 4 * bar + bar / 4);
    CHECK_FALSE(clips.set_place(target, "soon").empty());
    CHECK(clips.set_length(target, "1 bar 2 beats").empty());
    CHECK(rig.on_timeline(rig.tone).plays_for() == bar + bar / 2);
    CHECK_FALSE(clips.set_length(target, "0").empty());

    CHECK(clips.set_fade(target, Edge::start, "1 bar").empty());
    CHECK(clips.set_fade_curve(target, Edge::start, "-35 %").empty());
    CHECK_FALSE(clips.set_fade_curve(target, Edge::start, "101").empty());
    // Only as long as there is room for, and it says so.
    CHECK_FALSE(clips.set_fade(target, Edge::end, "1 bar").empty());
    CHECK(rig.on_timeline(rig.tone).fade_in == Fade{bar, -0.35});
    CHECK(rig.on_timeline(rig.tone).fade_out == Fade{bar / 2, 0.0});
    auto shown = *clips.view().on_timeline;
    CHECK(shown.fade_in == "1 bar");
    CHECK(shown.fade_out == "2 beats");
    CHECK(ClipModel::curve_text(shown.curve_in) == "-35 %");

    // Not stretched, in time.
    CHECK(clips.set_stretch(target, false).empty());
    CHECK(clips.set_fade(target, Edge::end, "0").empty());
    CHECK(clips.set_length(target, "2.5").empty());
    CHECK(clips.set_fade(target, Edge::start, "250 ms").empty());
    CHECK(rig.on_timeline(rig.tone).fade_in.length == 12'000);
    shown = *clips.view().on_timeline;
    CHECK(shown.length == "2.500 s");
    CHECK(shown.fade_in == "0.250 s");

    // Each was a step.
    REQUIRE(rig.session.undo());
    CHECK(rig.on_timeline(rig.tone).fade_in.length != 12'000);

    // One in a Slot has none of them.
    CHECK_FALSE(clips.set_place(rig.select_audio(), "3").empty());
}

TEST_CASE("What a clip on the Timeline plays is typed, and stays clear of the next",
          "[app][UI-129][TLN-5][TED-11]")
{
    PlacedRig rig;
    ClipModel& clips = rig.clips;
    const auto target = rig.select(rig.tone);
    CHECK(clips.set_loop(target, false).empty());
    CHECK(clips.set_position(target, Field::end, "2.1").empty());
    CHECK(clips.set_fade(target, Edge::end, "1 bar").empty());
    CHECK(clips.set_position(target, Field::end, "1.3").empty());
    CHECK(rig.on_timeline(rig.tone).fade_out.length == bar / 2); // no longer than the clip
    const ClipId next =
        copy_to_timeline(rig.session.project(), rig.audio().id, rig.sound, 3 * bar);
    CHECK(clips.set_position(target, Field::end, "3.1").empty());
    CHECK(rig.on_timeline(rig.tone).plays_for() == bar);
    CHECK(rig.on_timeline(next).position == 3 * bar);
}

TEST_CASE("A crossfade into the next clip is typed, and its shape chosen",
          "[app][UI-129][TED-13]")
{
    PlacedRig rig;
    ClipModel& clips = rig.clips;
    const auto target = rig.select(rig.tone);
    CHECK_FALSE(clips.set_crossfade(target, "1 beat").empty());
    REQUIRE(rig.session.project().split_clip(rig.tone, 3 * bar));
    CHECK(clips.view().on_timeline->can_crossfade);
    CHECK(clips.set_crossfade(target, "2 beats").empty());
    CHECK(clips.set_crossfade_shape(target, Crossfade::Shape::equal_gain).empty());
    CHECK(rig.on_timeline(rig.tone).crossfade
          == Crossfade{.length = bar / 2, .shape = Crossfade::Shape::equal_gain});
    CHECK(clips.view().on_timeline->crossfade == "2 beats");
    CHECK(clips.set_crossfade(target, "0").empty());
    CHECK_FALSE(rig.on_timeline(rig.tone).crossfade);
    CHECK_FALSE(clips.set_crossfade_shape(target, Crossfade::Shape::equal_gain).empty());
}

TEST_CASE("A clip on the Timeline plays from a place in it, and shows where it is",
          "[app][UI-129][GRID-51]")
{
    PlacedRig rig;
    OfflineRenderer renderer(rig.engine, stereo);
    rig.engine.update(rig.session.project());
    (void)renderer.render(64);
    const auto target = rig.select(rig.tone);
    CHECK_FALSE(rig.clips.view().playing);
    CHECK(rig.clips.play_from(target, 0.5).empty()); // the second bar of two
    for (int n = 0; n < 400 && !rig.clips.view().playing; ++n) {
        (void)renderer.render(64);
    }
    const auto state = rig.engine.transport().state();
    CHECK(state.playing);
    CHECK(state.tick >= 3 * bar);
    CHECK(state.tick < 3 * bar + bar / 2);
    REQUIRE(rig.clips.view().playing);
    CHECK(*rig.clips.view().playing == Approx(0.5).margin(0.2));
}

TEST_CASE("A clip is reversed in a Slot or on the Timeline, one without a file not",
          "[app][TED-10]")
{
    PlacedRig rig;
    ClipModel& clips = rig.clips;
    const auto target = rig.select(rig.tone);
    CHECK_FALSE(clips.view().reversed);
    CHECK(clips.set_reversed(target, true).empty());
    CHECK(clips.view().reversed);
    CHECK(clips.set_reversed(target, true).empty()); // as it is
    CHECK(clips.view().reversed);
    CHECK_FALSE(rig.audio().reversed); // the Slot's is another
    CHECK(clips.set_reversed(target, false).empty());
    CHECK_FALSE(clips.view().reversed);
    CHECK_FALSE(clips.set_reversed(rig.select(rig.notes), true).empty());
}

TEST_CASE("Transients are added, dragged and deleted in the Clip tab", "[app][AUD-53][PRJ-30]")
{
    Rig rig;
    const ClipModel::Target target = rig.select_audio();
    const auto positions = [&rig] {
        std::vector<double> all;
        for (const auto& each : rig.clips.view().transients) {
            all.push_back(each.position);
        }
        return all;
    };
    CHECK(rig.clips.set_transient_sensitivity(target, 0.0).empty());
    CHECK(rig.clips.view().transient_sensitivity == 0.0);
    REQUIRE(positions().empty());
    CHECK(rig.clips.add_transient(target, 0.25).empty());
    CHECK(rig.clips.add_transient(target, 0.75).empty());
    CHECK(rig.clips.add_transient(target, 0.75) == "There is a transient there already.");
    CHECK(positions() == std::vector<double>{0.25, 0.75});

    // A drag is one undo step, and goes no further than the next one.
    const Gesture drag = Gesture::start();
    for (const double to : {0.4, 0.6, 0.9}) {
        CHECK(rig.clips.move_transient(target, 0, to, drag).empty());
    }
    REQUIRE(positions().size() == 2);
    CHECK(positions()[0] == Approx(0.75).margin(0.001));
    CHECK(positions()[0] < 0.75);
    REQUIRE(rig.session.undo());
    CHECK(positions() == std::vector<double>{0.25, 0.75});

    CHECK(rig.clips.delete_transient(target, 0).empty());
    CHECK(positions() == std::vector<double>{0.75});
    CHECK_FALSE(rig.clips.delete_transient(target, 1).empty());
    CHECK_FALSE(rig.clips.move_transient(target, 1, 0.1).empty());
    CHECK_FALSE(rig.clips.add_transient(rig.select_midi(), 0.5).empty());
}

TEST_CASE("The Clip tab says where a clip's tempo comes from, and finds it again",
          "[app][AUD-54][AUD-57][AUD-58]")
{
    Rig rig;
    const ClipModel::Target target = rig.select_audio();
    CHECK(rig.clips.view().tempo_from == "Tempo: from its length");
    CHECK(rig.clips.halve_source_tempo(target).empty());
    CHECK(rig.clips.view().tempo_from == "Tempo: as set");
    CHECK(rig.clips.find_tempo_again(target).empty());
    CHECK(rig.clips.view().tempo_from == "Tempo: from its length");
    CHECK(rig.clips.view().source_tempo == "120.00");
    CHECK(rig.session.undo());
    CHECK(rig.clips.view().tempo_from == "Tempo: as set");
    // A level tone has no beats.
    CHECK_FALSE(rig.clips.follow_beats(target, ClipModel::Follow::bars).empty());
    CHECK(rig.clips.view().tempo_from == "Tempo: as set");
    CHECK_FALSE(rig.clips.follow_beats(rig.select_midi(), ClipModel::Follow::bars).empty());
}

TEST_CASE("Hits are pinned and quantized from the Clip tab", "[app][AUD-59][AUD-60][PRJ-30]")
{
    Rig rig;
    const ClipModel::Target target = rig.select_audio();
    CHECK(rig.clips.set_transient_sensitivity(target, 0.0).empty());
    CHECK_FALSE(rig.clips.set_anchors_on_transients(target, {}).empty());
    CHECK_FALSE(rig.clips.quantize(target, 0, 1.0, {}).empty());
    CHECK(rig.clips.add_transient(target, 0.26).empty()); // a little after the bar's third beat
    CHECK(rig.clips.transient_near(target, 0.265, 0.01) == Approx(0.26));
    CHECK(rig.clips.transient_near(target, 0.28, 0.01) == 0.28);
    // It is not in the other half.
    CHECK_FALSE(rig.clips.quantize(target, 0, 1.0, {.from = 1.0, .to = 0.5}).empty());

    CHECK(rig.clips.set_anchors_on_transients(target, {}).empty());
    REQUIRE(rig.audio().anchors.size() == 3);
    CHECK(rig.audio().anchors[1].tick == Approx(0.52 * bar).margin(400));
    CHECK(rig.clips.quantize(target, 0, 0.0, {}).empty());
    CHECK(rig.audio().anchors[1].tick == Approx(0.52 * bar).margin(400));
    CHECK(rig.clips.quantize(target, 0, 0.5, {}).empty());
    CHECK(rig.audio().anchors[1].tick == Approx(0.51 * bar).margin(400));
    CHECK(rig.session.undo());
    CHECK(rig.clips.quantize(target, 0, 1.0, {}).empty());
    REQUIRE(rig.audio().anchors.size() == 3);
    CHECK(rig.audio().anchors[1].tick == bar / 2);
    CHECK(rig.session.undo());
    CHECK(rig.audio().anchors[1].tick == Approx(0.52 * bar).margin(400));
}

TEST_CASE("How a clip is sliced is set in the Clip tab", "[app][AUD-61][AUD-62][AUD-63][AUD-65]")
{
    Rig rig;
    const ClipModel::Target target = rig.select_audio();
    CHECK(rig.clips.set_transient_sensitivity(target, 0.0).empty());
    CHECK(rig.clips.view().cuts.empty());
    CHECK(rig.clips.set_stretch_mode(target, StretchMode::slices).empty());
    CHECK(rig.clips.add_transient(target, 0.375).empty());
    CHECK(rig.clips.view().cuts == std::vector<double>{0.0, 0.375, 1.0});
    CHECK(rig.clips.set_cut_at(target, CutAt::quarter).empty());
    CHECK(rig.clips.view().cuts.size() == 9); // two bars
    CHECK(rig.clips.view().cuts[3] == Approx(0.375));

    CHECK(rig.clips.set_slice_length(target, "40").empty());
    CHECK(rig.clips.set_slice_fill(target, false).empty());
    CHECK_FALSE(rig.clips.set_slice_length(target, "short").empty());
    CHECK(rig.clips.view().slices
          == SliceSettings{.cut_at = CutAt::quarter, .length = 0.4, .fill = false});
    CHECK(rig.clips.set_slice_length(target, "0 %").empty());
    CHECK(rig.clips.view().slices.length == 0.01);
    CHECK(rig.clips.set_transpose(target, 3).empty());
    CHECK(rig.session.undo());
    CHECK(rig.session.undo());
    CHECK(rig.clips.view().slices.length == 0.4);
}

TEST_CASE("The slices of a clip are moved by a groove, and written where they are heard",
          "[app][GRV-3][GRV-5][GRV-6]")
{
    Rig rig;
    const ClipModel::Target target = rig.select_audio();
    CHECK(rig.clips.set_transient_sensitivity(target, 0.0).empty());
    CHECK(rig.clips.add_transient(target, 0.25).empty()); // at half a bar, on the grid
    constexpr Tick eighth = bar / 8;
    const Groove late{.name = "Late", .step = eighth, .steps = {{.move = 6'000}}};

    // Another mode has none.
    CHECK_FALSE(rig.clips.set_groove(target, late).empty());
    CHECK(rig.session.project().grooves().empty());
    REQUIRE(rig.clips.set_stretch_mode(target, StretchMode::slices).empty());
    CHECK_FALSE(rig.clips.view().groove);
    CHECK(rig.clips.its_groove() == nullptr);
    CHECK(rig.clips.set_groove(target, late).empty());
    REQUIRE(rig.clips.view().groove);
    CHECK(rig.clips.view().groove_name == "Late");
    REQUIRE(rig.clips.its_groove() != nullptr);
    CHECK(rig.clips.its_groove()->steps == late.steps);

    GrooveUse use = *rig.clips.view().groove;
    use.timing = 50;
    CHECK(rig.clips.change_groove(target, use).empty());
    CHECK(rig.clips.view().groove->timing == 50);
    // Another groove keeps the amounts.
    CHECK(rig.clips.set_groove(target, factory_grooves().front()).empty());
    CHECK(rig.clips.view().groove->timing == 50);
    CHECK(rig.session.undo());

    // Not shown in another mode, and there again after.
    CHECK(rig.clips.set_stretch_mode(target, StretchMode::repitch).empty());
    CHECK_FALSE(rig.clips.view().groove);
    CHECK_FALSE(rig.clips.write_groove(target).empty());
    CHECK(rig.session.undo());
    REQUIRE(rig.clips.view().groove);

    CHECK(rig.clips.write_groove(target).empty());
    CHECK_FALSE(rig.clips.view().groove);
    CHECK(std::ranges::any_of(rig.audio().anchors, [](const Anchor& each) {
        return std::abs(each.tick - (bar / 2 + 3'000)) <= 1;
    }));
    CHECK(rig.session.undo());
    CHECK(rig.clips.set_groove(target, std::nullopt).empty());
    CHECK_FALSE(rig.clips.view().groove);
    // A MIDI clip has its own editor for it.
    CHECK_FALSE(rig.clips.set_groove(rig.select_midi(), late).empty());
}

TEST_CASE("A groove is taken from any audio clip with transients", "[app][GRV-2]")
{
    Rig rig;
    const ClipModel::Target target = rig.select_audio();
    CHECK(rig.clips.take_groove(target, 4) == "There is no folder for grooves.");
    rig.grooves.set_folder(rig.elsewhere.path() / "Grooves");
    CHECK(rig.clips.set_transient_sensitivity(target, 0.0).empty());
    CHECK(rig.clips.take_groove(target, 4).starts_with("The clip has no transients"));
    CHECK(rig.clips.add_transient(target, 0.26).empty()); // 0.02 bars late
    CHECK(rig.clips.take_groove(target, 2) == "Saved as the groove \"tone 1-8\".");
    CHECK(rig.clips.take_groove(target, 2) == "Saved as the groove \"tone 1-8 (2)\".");
    const auto all = rig.grooves.choices();
    const auto taken = std::ranges::find(all, std::string("tone 1-8"), &GroovesModel::Choice::label);
    REQUIRE(taken != all.end());
    CHECK(taken->from == GroovesModel::From::user);
    REQUIRE(taken->groove.steps.size() > 4);
    CHECK(taken->groove.steps[4].move == Approx(0.02 * bar).margin(400));
}

TEST_CASE("The Stretch modes are called Tape, Smooth and Slices", "[app][AUD-67]")
{
    CHECK(stretch_mode_name(StretchMode::repitch) == "Tape");
    CHECK(stretch_mode_name(StretchMode::high_quality) == "Smooth");
    CHECK(stretch_mode_name(StretchMode::slices) == "Slices");
}
