// SPDX-License-Identifier: AGPL-3.0-or-later

// The selected clip's properties in the detail area (UI-4, AUD-40 to AUD-48,
// MID-10) and what each edit does to the Project and the sound.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/project_session.hpp>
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
    ProjectSession session{engine, scratch.path() / "Untitled",
                           MediaServices{.cache = std::make_shared<DecodeCache>(cache.path()),
                                         .worker = nullptr}};
    std::chrono::steady_clock::time_point now{};
    ClipModel clips{session, engine, [this] { return now; }};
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
    const AudioClip& audio() { return *session.project().tracks().at(0).slots.at(0).clip; }
    const MidiClip& midi()
    {
        return *session.project().tracks().at(midi_track).slots.at(0).midi_clip;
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
          "[app][UI-4][UI-20][AUD-40][AUD-41][AUD-42][AUD-44][AUD-45][AUD-46][AUD-47]")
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
    SECTION("Stretch mode")
    {
        message = rig.clips.set_stretch_mode(target, StretchMode::high_quality);
        CHECK(clip.stretch_mode == StretchMode::high_quality);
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
          "[app][UI-4][UI-20][MID-10]")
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

    // The first move is heard at once.
    CHECK(rig.clips.set_gain_db(target, -6.0).empty());
    CHECK(heard() == Approx(0.501).margin(0.001));
    // Those just after are in the Project but held back from the engine...
    rig.now += ClipModel::gain_interval / 2;
    CHECK(rig.clips.set_gain_db(target, -12.0).empty());
    CHECK(rig.clips.set_gain_db(target, -20.0).empty());
    CHECK(rig.audio().gain_db == -20.0);
    rig.clips.poll();
    CHECK(heard() == Approx(0.501).margin(0.001));
    // ...until the interval is over, and the last of them is never lost.
    rig.now += ClipModel::gain_interval;
    rig.clips.poll();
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
