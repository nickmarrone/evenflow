// SPDX-License-Identifier: AGPL-3.0-or-later

// Recording inputs from the window (UI-140 to UI-144, UI-146): the arm buttons, the menu of
// Record, the levels, and the clip that grows.

#include "app_window.hpp"
#include "../engine/wav_writer.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <evenflow/app/app_preferences.hpp>
#include <evenflow/app/audio_settings.hpp>
#include <evenflow/app/command_mappings.hpp>
#include <evenflow/app/midi_port_settings.hpp>
#include <evenflow/engine/recording_list.hpp>
#include <evenflow/engine/sound_recorder.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::test::ui;

namespace {

void offer_inputs(const AppWindow& app)
{
    evenflow::app::AudioSettings settings;
    settings.inputs = evenflow::app::ChannelLayout("In", 2);
    REQUIRE(evenflow::app::save_audio_settings(app.settings() / "audio.conf", settings));
}

std::filesystem::path pictures()
{
    const auto folder = std::filesystem::path(EVENFLOW_UI_FAILURES).parent_path() / "ui-pictures";
    std::filesystem::create_directories(folder);
    return folder;
}

// A song with a recording in which the device lost 3 ms, a beat in.
void write_recording(const AppWindow& app)
{
    using namespace evenflow::engine;
    const auto folder = app.home() / "Song";
    std::filesystem::create_directories(folder);
    Project project(folder, 1);
    const auto wav = app.home() / "Voice 1.wav";
    evenflow::test::write_file(
        wav, evenflow::test::float_wav_file(48'000, {std::vector<float>(96'000, 0.25F)}));
    const TrackId voice = project.add_audio_track("Voice");
    TimelineClip clip = project.read_audio_clip(wav, true, MediaStorage::copy);
    clip.clip.audio()->gaps.push_back({.frame = 24'000, .lost = 144});
    (void)project.place_clip(voice, std::move(clip), 0);
    save_project(project);
}

// The same song, saved, with a recording that a crash left out of it.
void leave_recording(const AppWindow& app)
{
    using namespace evenflow::engine;
    write_recording(app);
    const auto folder = app.home() / "Song";
    FileSystemDisk disk;
    SoundRecorder recorder(disk, 48'000);
    const auto sound = recorder.begin(folder / "media" / "Bass 1.wav", 1);
    REQUIRE(sound != nullptr);
    const std::vector<float> level(96'000, 0.25F);
    recorder.write(*sound, level.data(), nullptr, level.size());
    recorder.end(*sound);
    while (!sound->finished()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    write_recording_list(folder, {{.file = std::filesystem::path("media") / "Bass 1.wav",
                                   .track = "Bass",
                                   .at = 4 * ticks_per_quarter_note}});
}

const Path record{"Transport", "button:Record"};
const Path more{"Transport", "button:Record settings"};

auto tip_begins(const std::string& words)
{
    return [words](const Part& part) { return part.tip.starts_with(words); };
}

} // namespace

TEST_CASE("Inputs are armed and recorded, and their clips grow in the Timeline",
          "[ui][UI-140][UI-141][UI-142][UI-143][UI-144][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_inputs}};
    heighten(app);
    add_midi_track(app);
    const Path arm{"Mixer", "button:Audio 1 arm"};
    const Path keys{"Mixer", "button:MIDI 1 arm"};
    app.wait_until(arm, "has no input", tip_begins("Has no input"));
    app.click(arm);
    app.wait_until({"Status bar", "Message"}, "says why", [](const Part& part) {
        return part.value.starts_with("Audio 1 has no input.");
    });
    app.choose({"Mixer", "choice:Audio 1 input"}, "In 1");
    app.wait_until(arm, "can be armed", tip_begins("Arms this track"));
    CHECK_FALSE(app.shows({"Mixer", "Audio 1 input level"}));
    app.click(arm);
    app.wait_until(arm, "is armed", is_on);
    app.wait_for({"Mixer", "meter:Audio 1 input level"});
    app.click(keys);
    app.wait_until(keys, "is armed", is_on);
    app.wait_until(record, "is off", tip_begins("Records what comes in on the armed tracks into"));

    // Its menu.
    app.click(more);
    app.wait_until({"Record settings", "2 tracks are armed"}, "is there",
                   [](const Part&) { return true; });
    app.click({"Record settings", "toggle:Add notes"});
    app.wait_until({"Record settings", "toggle:Add notes"}, "is on", is_on);
    app.click({"Record settings", "toggle:Add notes"});
    app.wait_until({"Record settings", "toggle:Add notes"}, "is off", is_off);
    app.press("escape");
    app.wait_gone({"Record settings", "toggle:Add notes"});

    app.press("ctrl+t"); // to the Timeline
    const Path in_row{"Timeline", "button:Audio 1 arm"};
    app.wait_until(in_row, "is armed", is_on);
    app.click(record);
    app.wait_until(record, "waits", tip_begins("Waits"));
    app.click({"Transport", "button:Play"});
    app.wait_until(record, "records", tip_begins("Records what comes in on the armed tracks;"));
    app.wait_until(in_row, "records", tip_begins("Records what comes in."));
    app.wait_until({"Timeline", "clip:Audio 1, recording"}, "has a bar", [](const Part& part) {
        return part.value.starts_with("audio, records, 1 bar");
    });
    app.wait_for({"Timeline", "clip:MIDI 1, recording"});
    app.save_picture(pictures() / "recording.png");
    app.click(record);
    app.click({"Transport", "button:Stop"});
    app.wait_until({"Status bar", "Message"}, "says what was recorded", [](const Part& part) {
        return part.value.starts_with("Recorded into the Timeline: Audio 1, ");
    });
    app.wait_gone({"Timeline", "clip:Audio 1, recording"});
    app.wait_for({"Timeline", "clip:Audio 1 1"});

    app.click(more);
    app.click({"Record settings", "button:Disarm all"});
    app.wait_until(in_row, "is not armed", is_off);
    app.click({"Transport", "button:Stop"}); // a click elsewhere closes it
    app.wait_gone({"Record settings", "button:Disarm all"});
}

TEST_CASE("Bars are counted in, and Punch records the loop range alone",
          "[ui][UI-143][REC-19][REC-21][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_inputs}};
    heighten(app);
    app.choose({"Mixer", "choice:Audio 1 input"}, "In 1");
    const Path arm{"Mixer", "button:Audio 1 arm"};
    app.wait_until(arm, "can be armed", tip_begins("Arms this track"));
    app.click(arm);
    app.wait_until(arm, "is armed", is_on);
    app.press("ctrl+t");
    const Path loop{"Timeline", "loop:Loop range"};
    const auto punches = [](const Part& part) { return part.value.ends_with(", Punch"); };

    app.click(more);
    app.wait_until({"Record settings", "button:No count-in"}, "is chosen", is_on);
    app.click({"Record settings", "button:Count-in of 1 bar"});
    app.click({"Record settings", "button:Count-in of 4 bars"});
    app.click({"Record settings", "button:Count-in of 2 bars"});
    app.wait_until({"Record settings", "button:Count-in of 2 bars"}, "is chosen", is_on);
    app.click({"Record settings", "toggle:Punch"});
    app.wait_until({"Record settings", "toggle:Punch"}, "is on", is_on);
    app.wait_until(loop, "has the sign of Punch", punches);
    app.save_picture(pictures() / "record-menu.png");
    app.press("escape");
    app.wait_gone({"Record settings", "toggle:Punch"});

    app.press("ctrl+shift+p");
    app.wait_until(loop, "is without it", std::not_fn(punches));

    app.click(record);
    app.wait_until(record, "waits", tip_begins("Waits for the transport to run"));
    app.press("space");
    app.wait_until(record, "counts", tip_begins("Counted in: 2 bars are left"));
    app.save_picture(pictures() / "count-in.png");
    app.press("space"); // ends it
    app.wait_until(record, "waits", tip_begins("Waits for the transport to run"));
    app.press("space");
    app.wait_until(record, "counts on", tip_begins("Counted in: 1 bar is left"));
    app.wait_until(record, "records", tip_begins("Records what comes in on the armed tracks;"));
    app.press("space");
    // The first file was of the count-in that came to nothing, and is gone.
    app.wait_for({"Timeline", "clip:Audio 1 2"});

    app.press("ctrl+shift+p");
    app.wait_until(loop, "has it again", punches);
    app.save_picture(pictures() / "punch.png");
    app.click(record);
    app.wait_until(record, "waits for the range",
                   tip_begins("Waits for the transport to come into the loop range"));
    app.click(record);
    app.wait_until(record, "is off", tip_begins("Records what comes in on the armed tracks "
                                                "inside the loop range"));
}

TEST_CASE("What was played is kept from its button and the keys, as far back as the settings say",
          "[ui][UI-145][UI-154][REC-38][REC-39][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_inputs}};
    heighten(app);
    const Path keep{"Transport", "button:Keep what was played"};
    const Path message{"Status bar", "Message"};
    app.wait_for({"Transport", "button:Play"});
    CHECK_FALSE(app.shows(keep));
    const int play_at = app.part({"Transport", "button:Play"}).x;
    app.choose({"Mixer", "choice:Audio 1 input"}, "In 1");
    const Path arm{"Mixer", "button:Audio 1 arm"};
    app.wait_until(arm, "can be armed", tip_begins("Arms this track"));
    app.click(arm);
    app.wait_until(keep, "says how far back", tip_begins("Makes clips of what came in on the armed "
                                                         "tracks in the last 5 minutes"));
    CHECK(app.part({"Transport", "button:Play"}).x == play_at);
    app.save_picture(pictures() / "keep.png");

    // Nothing sounds at the test's inputs.
    app.click(keep);
    app.wait_value(message, "Nothing came in on the armed tracks.");
    app.click(arm);
    app.wait_gone(keep);

    app.press("ctrl+comma");
    const auto in_settings = [](const std::string& part) {
        return Path{"window:Settings", part};
    };
    app.wait_for(in_settings("choice:Memory for Keep what was played"));
    app.wait_value(in_settings("label:Memory taken"),
                   "23 MB a minute, 115 MB in all, for what is armed or one stereo input");
    app.choose(in_settings("choice:Memory for Keep what was played"), "10 minutes");
    app.wait_value(in_settings("label:Memory taken"),
                   "23 MB a minute, 230 MB in all, for what is armed or one stereo input");
    app.save_picture(pictures() / "keep-settings.png");
    app.wait_until("the choice is kept", [&] {
        const auto saved =
            evenflow::app::load_app_preferences(evenflow::app::app_preferences_file(app.settings()));
        return saved && saved->kept_minutes == 10;
    });
    app.close_window("Settings");
    app.wait_gone(in_settings("label:Memory taken"));
    app.click(arm);
    app.wait_until(keep, "goes further back", tip_begins("Makes clips of what came in on the armed "
                                                         "tracks in the last 10 minutes"));
    app.press("ctrl+shift+k");
    app.wait_value(message, "Nothing came in on the armed tracks.");
}

TEST_CASE("Record says when the performance is all it takes, and Ctrl-click arms one track alone",
          "[ui][TRK-37][UI-140][UI-143][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_inputs}};
    heighten(app);
    add_midi_track(app);
    app.choose({"Mixer", "choice:Audio 1 input"}, "In 2");
    const Path arm{"Mixer", "button:Audio 1 arm"};
    const Path keys{"Mixer", "button:MIDI 1 arm"};
    app.click(keys);
    app.wait_until(keys, "is armed", is_on);
    app.click(arm, "ctrl");
    app.wait_until(arm, "is armed", is_on);
    app.wait_until(keys, "is not armed", is_off);
    app.click(arm);
    app.wait_until(arm, "is not armed", is_off);
    app.click(record);
    app.click({"Transport", "button:Play"});
    app.wait_until(record, "records", tip_begins("Records what the Grid plays;"));
    app.save_picture(pictures() / "recording-the-performance.png");
    app.click(record);
}

TEST_CASE("The mark of a dropout says how long it was, and is dismissed", "[ui][UI-146][REC-32]")
{
    AppWindow app({.prepare = write_recording});
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    app.wait_for({"Grid", "track:Voice"});
    app.press("ctrl+t");
    const Path clip{"Timeline", "clip:Voice 1"};
    app.wait_until(clip, "has the mark", [](const Part& part) {
        return part.value.find("a dropout at 1.2.1, 3.0 ms") != std::string::npos;
    });
    app.click(clip);
    app.save_picture(pictures() / "dropout.png");
    app.pick_from_menu({"Edit", "Clips and Time", "Dismiss Dropout Marks"});
    app.wait_until(clip, "has none", [](const Part& part) {
        return part.value.find("dropout") == std::string::npos;
    });
    app.pick_from_menu({"Edit", "Undo Dismiss Dropout Marks"});
    app.wait_until(clip, "has it again", [](const Part& part) {
        return part.value.find("dropout") != std::string::npos;
    });
}

TEST_CASE("After a crash a Project never saved is offered with its recordings",
          "[ui][REC-28][REC-34][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_inputs}};
    heighten(app);
    app.choose({"Mixer", "choice:Audio 1 input"}, "In 1");
    app.click({"Mixer", "button:Audio 1 arm"});
    app.press("ctrl+t");
    app.click(record);
    app.click({"Transport", "button:Play"});
    app.wait_until({"Timeline", "clip:Audio 1, recording"}, "has two bars", [](const Part& part) {
        return part.value.starts_with("audio, records, 2 bars");
    });
    app.crash_and_restart();
    const Path question{"dialog:Restore the unsaved Project?"};
    app.wait_for(question);
    app.save_picture(pictures() / "restore-the-unsaved.png");
    // Left for later, it is offered at the next start again.
    app.click({question.front(), "button:Not now"});
    app.wait_gone(question);
    app.crash_and_restart();
    app.click({question.front(), "button:Restore"});
    app.wait_gone(question);
    app.wait_for({"Timeline", "clip:Audio 1 1"});

    // It goes only once the user knows what goes.
    const Path sure{"dialog:Delete the recordings?"};
    app.press("ctrl+q");
    app.click({"dialog:Save changes?", "button:Don't save"});
    app.wait_for(sure);
    app.save_picture(pictures() / "delete-the-recordings.png");
    app.click({sure.front(), "button:Cancel"});
    app.wait_gone(sure);
    app.wait_for({"Timeline", "clip:Audio 1 1"});
    app.press("ctrl+q");
    app.click({"dialog:Save changes?", "button:Don't save"});
    app.click({sure.front(), "button:Delete them"});
    app.restart_after_quit();
    app.wait_for({"Transport"});
    CHECK_FALSE(app.shows(question));
}

TEST_CASE("Recordings found are put on new tracks or left, from the list of problems",
          "[ui][PRJ-50]")
{
    AppWindow app({.prepare = leave_recording});
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    app.wait_for({"Grid", "track:Voice"});
    app.press("ctrl+t");
    app.click({"Status bar", "button:Problems"});
    SECTION("put on new tracks")
    {
        app.wait_for({"button:Put on new tracks"});
        app.save_picture(pictures() / "recordings-found.png");
        app.click({"button:Put on new tracks"});
        app.wait_until({"Timeline", "clip:Bass 1"}, "is where it was played", [](const Part& part) {
            return part.value.find("at 2.1.1") != std::string::npos;
        });
        app.wait_gone({"button:Put on new tracks"});
    }
    SECTION("left")
    {
        app.click({"button:Leave them"});
        app.wait_gone({"button:Leave them"});
        CHECK_FALSE(app.shows({"Timeline", "clip:Bass 1"}));
    }
}

TEST_CASE("A pedal starts and ends a recording", "[ui][MAP-4][MAP-9][TEST-26][sound]")
{
    // It presses at 1 s and at 3 s, and is let go in between; a pad starts another recording.
    AppWindow app{{.sound = true, .prepare = [](const AppWindow& window) {
        evenflow::app::MidiPortSettings ports;
        REQUIRE(ports.set_choice(evenflow::app::PortDirection::input, "MIDI In",
                                 {.track = true, .remote = true}));
        REQUIRE(save_midi_port_settings(evenflow::app::midi_port_settings_file(window.settings()), ports));
        evenflow::app::CommandMappings mappings;
        REQUIRE(mappings
                    .add({.port = "MIDI In",
                          .control = {.kind = evenflow::engine::ControlKind::control_change, .number = 64},
                          .command = evenflow::app::record_scene_command})
                    .empty());
        REQUIRE(mappings
                    .add({.port = "MIDI In",
                          .control = {.kind = evenflow::engine::ControlKind::note, .number = 36},
                          .command = evenflow::app::play_stop_command})
                    .empty());
        REQUIRE(save_command_mappings(evenflow::app::command_mappings_file(window.settings()), mappings));
    }}};
    add_midi_track(app);
    const Path arm{"Mixer", "button:MIDI 1 arm"};
    app.click(arm);
    app.wait_for({"Grid", "record control:MIDI 1, 1"});
    app.click({"Grid", "scene:2"});
    app.start_beside(EVENFLOW_TEST_CONTROLLER,
                     {"Evenflow:MIDI In", "1000ms", "176,64,127", "200ms", "176,64,0", "2800ms",
                      "176,64,127", "200ms", "176,64,0", "3000ms", "144,36,100", "100ms",
                      "128,36,0"});
    app.wait_for({"Grid", "records:MIDI 1, 2"});
    app.wait_until({"Grid", "slot:MIDI 1, 2"}, "holds a clip",
                   [](const Part& part) { return part.value.starts_with("MIDI 1 "); });
    // And the pad stops the transport.
    app.wait_until({"Transport", "Play"}, "is off", [](const Part& part) { return !part.on; });
}

TEST_CASE("Slots are recorded from their control, the keys and the menus",
          "[ui][GRID-72][GRID-73][GRID-75][GRID-77][UI-144][UI-156][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_inputs}};
    heighten(app);
    add_midi_track(app);
    app.choose({"Mixer", "choice:Audio 1 input"}, "In 1");
    const Path arm{"Mixer", "button:Audio 1 arm"};
    const Path keys{"Mixer", "button:MIDI 1 arm"};
    app.wait_until(arm, "can be armed", tip_begins("Arms this track"));
    app.wait_for({"Grid", "stop mark:Audio 1, 1"});
    app.click(arm);
    app.click(keys);
    app.wait_for({"Grid", "record control:Audio 1, 1"});
    app.wait_for({"Grid", "record control:MIDI 1, 1"});
    app.wait_gone({"Grid", "stop mark:Audio 1, 1"});

    // How long, in the menu of Record.
    app.click(more);
    app.wait_until({"Record settings", "button:Record length open"}, "is chosen", is_on);
    for (const char* length : {"Record length 1 bar", "Record length 2 bars",
                               "Record length 4 bars", "Record length 8 bars",
                               "Record length 16 bars"}) {
        const Path button{"Record settings", std::string("button:") + length};
        app.click(button);
        app.wait_until(button, "is chosen", is_on);
    }
    app.click({"Record settings", "button:Record length 2 bars"});
    app.save_picture(pictures() / "record-length.png");
    app.press("escape");
    app.wait_gone({"Record settings", "button:Record length open"});

    // From its control: that starts the transport, and after two bars it plays.
    // The number depends on whether the file of one that was called off is gone by then.
    const auto holds = [](const std::string& track) {
        return [track](const Part& part) { return part.value.starts_with(track + " "); };
    };
    const Path first{"Grid", "slot:Audio 1, 1"};
    app.click({"Grid", "record control:Audio 1, 1"});
    app.wait_until({"Grid", "records:Audio 1, 1"}, "has begun", [](const Part& part) {
        return part.value == "1 of 2, 1 left";
    });
    app.wait_until(arm, "records", tip_begins("Records what comes in."));
    app.wait_until(first, "plays", [](const Part& part) {
        return part.on && part.value == "Audio 1 1";
    });

    // From its menu, on a boundary that is far off: it waits, is to stop, and is called off.
    app.click({"Transport", "Launch quantization"});
    app.scroll({"menu item:1 bar"}, 5); // it opens at what is chosen, below the longer ones
    app.pick({"8 bars"});
    const Path second{"Grid", "slot:Audio 1, 2"};
    app.right_click(second);
    app.pick({"Record"});
    app.wait_for({"Grid", "waits to record:Audio 1, 2"});
    app.save_picture(pictures() / "slot-waits.png");
    app.right_click(second);
    app.pick({"Then stop"});
    app.right_click(second);
    app.pick({"Cancel recording"});
    app.wait_for({"Grid", "record control:Audio 1, 2"});

    // Return, on both ends, with an open length.
    app.click(more);
    app.click({"Record settings", "button:Record length open"});
    app.press("escape");
    app.choose({"Transport", "Launch quantization"}, "1 bar");
    app.click({"Grid", "record control:Audio 1, 2"});
    app.wait_until({"Grid", "records:Audio 1, 2"}, "is open", [](const Part& part) {
        return part.value == "1 bar, open end";
    });
    app.save_picture(pictures() / "slot-records.png");
    app.press("return");
    app.wait_until({"Grid", "records:Audio 1, 2"}, "is to end", [](const Part& part) {
        return part.value.starts_with("Ends 0.");
    });
    app.wait_until(second, "holds a clip", holds("Audio 1"));

    // Record Scene, on both tracks, from the keys, and ended from a Slot's menu and them.
    app.click({"Grid", "scene:4"});
    app.press("ctrl+shift+return");
    app.wait_for({"Grid", "records:Audio 1, 4"});
    app.wait_for({"Grid", "records:MIDI 1, 4"});
    app.save_picture(pictures() / "scene-records.png");
    app.right_click({"Grid", "slot:Audio 1, 4"});
    app.pick({"End recording"});
    app.wait_until({"Grid", "slot:Audio 1, 4"}, "holds a clip", holds("Audio 1"));
    app.click({"Grid", "scene:4"});
    app.press("ctrl+shift+return");
    app.wait_until({"Grid", "slot:MIDI 1, 4"}, "holds a clip", holds("MIDI 1"));
    app.right_click({"Grid", "scene:5"});
    app.pick({"Record Scene"});
    app.wait_for({"Grid", "records:MIDI 1, 5"});
    app.press("ctrl+shift+return");
    app.wait_until({"Grid", "slot:MIDI 1, 5"}, "holds a clip", holds("MIDI 1"));

    // Below the last clip.
    app.click({"Grid", "track:Audio 1"});
    app.pick_from_menu({"Edit", "Timeline", "Record into the Next Empty Slot"});
    app.wait_for({"Grid", "records:Audio 1, 6"});
    app.press("space");
    app.wait_until({"Grid", "slot:Audio 1, 6"}, "holds a clip", holds("Audio 1"));
}

TEST_CASE("Notes are added to the clip of a Slot from its control and its menu",
          "[ui][GRID-76][sound]")
{
    AppWindow app{{.sound = true}};
    heighten(app);
    add_midi_track(app);
    const Path slot{"Grid", "slot:MIDI 1, 1"};
    const Path control{"Grid", "add notes:MIDI 1, 1"};
    app.click(slot);
    app.wait_value(slot, "MIDI clip");
    CHECK_FALSE(app.shows(control));
    app.click({"Mixer", "button:MIDI 1 arm"});
    app.wait_until(control, "is off", is_off);
    app.click(control);
    app.wait_until(control, "is on", is_on);
    app.wait_until(slot, "plays", is_on);
    app.save_picture(pictures() / "add-notes.png");
    app.click(control);
    app.wait_until(control, "is off again", is_off);
    app.right_click(slot);
    app.pick({"Add notes"});
    app.wait_until(control, "is on again", is_on);
    app.click({"Mixer", "button:MIDI 1 arm"});
    app.wait_gone(control);
}

TEST_CASE("A Slot is recorded and looped, and a take chosen, without the mouse",
          "[ui][UI-156][UI-157][TEST-23][sound]")
{
    AppWindow app{{.sound = true, .prepare = [](const AppWindow& starts) {
        using namespace evenflow::engine;
        offer_inputs(starts);
        const auto folder = starts.home() / "Song";
        std::filesystem::create_directories(folder);
        Project project(folder, 4);
        const TrackId voice = project.add_audio_track("Voice");
        project.add_midi_track("Bass");
        project.set_hardware_input(voice, "In 1");
        for (int n = 1; n <= 2; ++n) {
            const auto wav = starts.home() / ("Voice " + std::to_string(n) + ".wav");
            evenflow::test::write_file(
                wav, evenflow::test::float_wav_file(
                         48'000, {std::vector<float>(192'000, 0.1F * static_cast<float>(n))}));
            (void)project.add_takes(voice,
                                    {project.read_audio_clip(wav, true, MediaStorage::copy)});
        }
        save_project(project);
    }}};
    app.press("ctrl+o");
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    app.wait_for({"Grid", "track:Voice"});

    // The arrows go from the head of the track to its Slot; Return records there and ends that.
    for (int n = 0; n < 8 && !app.keys_in("Grid"); ++n) {
        app.press("f6");
    }
    REQUIRE(app.keys_in("Grid"));
    // From wherever they are: to the first Scene, its first Slot, and up to the head.
    for (const char* const key : {"left", "left", "left", "up", "up", "right", "up"}) {
        app.press(key);
    }
    app.wait_until({"Grid", "track:Voice"}, "is selected",
                   [](const Part& part) { return part.selected; });
    const Path arm{"Mixer", "button:Voice arm"};
    app.press("ctrl+j");
    app.wait_until(arm, "is armed", is_on);
    app.press("ctrl+j");
    app.wait_until(arm, "is off", [](const Part& part) { return !part.on; });
    app.press("ctrl+j");
    app.wait_until(arm, "is armed", is_on);
    app.press("down");
    app.press("return");
    app.wait_for({"Grid", "records:Voice, 1"});
    app.press("return");
    app.wait_until({"Grid", "slot:Voice, 1"}, "loops what was recorded", [](const Part& part) {
        return part.on && part.value.starts_with("Voice");
    });
    app.press("space");
    app.press("up"); // to the track again

    // The takes on the Timeline.
    app.press("ctrl+t");
    app.wait_for({"Timeline", "track:Voice"});
    app.press("ctrl+shift+t");
    const Path strip{"Timeline", "Takes: Voice, Take 1"};
    app.wait_for(strip);
    app.tab_to(strip);
    app.press("escape");
    app.press("return");
    Path take = strip;
    take.push_back("take:Take 1");
    app.wait_until(take, "is used", [](const Part& part) {
        return part.value.find("used 1.1.1 to ") != std::string::npos;
    });
}
