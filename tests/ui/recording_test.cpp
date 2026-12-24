// SPDX-License-Identifier: AGPL-3.0-or-later

// Recording inputs from the window (UI-140 to UI-144, UI-146): the arm buttons, the menu of
// Record, the levels, and the clip that grows.

#include "app_window.hpp"
#include "../engine/wav_writer.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <evenflow/app/audio_settings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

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

const Path record{"Transport", "button:Record"};
const Path more{"Transport", "button:Record settings"};

auto tip_begins(const std::string& words)
{
    return [words](const Part& part) { return part.tip.starts_with(words); };
}

} // namespace

TEST_CASE("Inputs are armed and recorded, and their clips grow in the Timeline",
          "[ui][UI-140][UI-141][UI-142][UI-143][UI-144][serial]")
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

TEST_CASE("Record says when the performance is all it takes, and Ctrl-click arms one track alone",
          "[ui][TRK-37][UI-140][UI-143][serial]")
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
