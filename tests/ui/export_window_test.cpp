// SPDX-License-Identifier: AGPL-3.0-or-later

// The export window (UI-136, EXP-12, EXP-16).

#include "app_window.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <evenflow/app/audio_settings.hpp>
#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/effects.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

namespace {

using namespace evenflow::test::ui;
using Catch::Matchers::ContainsSubstring;

const Path window{"window:Export"};
Path in_window(const std::string& part)
{
    return {"window:Export", part};
}

// The Project of the tests with the Timeline, whose kick has lost its file.
AppWindow::Options song_with_a_gap()
{
    return {.prepare = [](const AppWindow& app) {
        const std::filesystem::path home = app.home();
        write_song(home / "Song");
        for (const auto& entry :
             std::filesystem::recursive_directory_iterator(home / "Song" / "media")) {
            if (entry.path().extension() == ".wav") {
                std::filesystem::remove(entry.path());
                break;
            }
        }
    }};
}

// Four seconds of a track whose sound goes out and comes in again.
void write_song_with_gear(const AppWindow& app)
{
    using namespace evenflow::engine;
    using namespace evenflow::test;
    const std::filesystem::path folder = app.home() / "Song";
    std::filesystem::create_directories(folder);
    Project project(folder, 4);
    const auto wav = app.home() / "Tone.wav";
    write_file(wav, evenflow::test::float_wav_file(48'000, {std::vector<float>(96'000, 0.2F)}));
    const TrackId bass = project.add_audio_track("Bass");
    const ClipId tone = project.import_audio_clip(bass, 0, wav).id;
    (void)copy_to_timeline(project, tone, bass, 0);
    (void)copy_to_timeline(project, tone, bass, song_bar);
    EffectDevice gear = EffectDevice::of(EffectKind::hardware_effect);
    gear.cables.output = "Out 3";
    gear.cables.input = "In 1";
    project.add_device(bass, gear);
    save_project(project);

    evenflow::app::AudioSettings settings;
    settings.outputs.set_count(4, "Out");
    settings.inputs = evenflow::app::ChannelLayout("In", 2);
    REQUIRE(evenflow::app::save_audio_settings(app.settings() / "audio.conf", settings));
}

} // namespace

TEST_CASE("The Timeline is exported, with a word on what is missing", "[ui][UI-136][EXP-12][EXP-16]")
{
    AppWindow app(song_with_a_gap());
    open_song(app);
    app.pick_from_menu({"File", "Export..."});
    app.wait_for(window);
    app.wait_until(in_window("label:Notes"), "says what is missing", says_something);
    CHECK_THAT(app.value(in_window("label:Notes")), ContainsSubstring("is missing. It will be silent."));
    CHECK_FALSE(app.part(in_window("button:Export")).enabled); // where to?

    const auto out = app.home() / "Out";
    std::filesystem::create_directories(out);
    app.click(in_window("button:Choose the folder"));
    app.answer_chooser("Choose the folder for the files", out);
    app.wait_until(in_window("button:Export"), "can be pressed",
                   [](const Part& part) { return part.enabled; });
    CHECK(app.value(in_window("label:Folder chosen")) == out.string());

    // What, from where to where, and into which files.
    app.click(in_window("button:All tracks"));
    app.wait_until(in_window("toggle:Also the tracks inside them"), "can be used",
                   [](const Part& part) { return part.enabled; });
    app.click(in_window("toggle:Also the tracks inside them"));
    app.click(in_window("button:Loop range"));
    wait_on(app, in_window("button:Loop range"));
    app.click(in_window("button:Selection"));
    app.wait_value(in_window("label:Files to come"), "No time is selected on the Timeline.");
    app.click(in_window("button:Whole Timeline"));
    app.click(in_window("choice:File format"));
    app.pick({"FLAC"});
    app.click(in_window("choice:Bits"));
    app.pick({"16 bits"});
    wait_on(app, in_window("toggle:Dither"));
    app.click(in_window("toggle:Dither"));
    wait_off(app, in_window("toggle:Dither"));
    app.click(in_window("choice:Sample rate"));
    app.pick({"44.1 kHz"});
    app.enter(in_window("editor:Seconds of tail at most"), "2");
    app.click(in_window("toggle:As a loop"));
    wait_off(app, in_window("toggle:Tail"));
    app.click(in_window("toggle:As a loop"));
    wait_on(app, in_window("toggle:Tail"));
    app.click(in_window("toggle:Tail"));
    wait_off(app, in_window("toggle:Tail"));

    app.click(in_window("button:Chosen tracks"));
    app.click(in_window("toggle:Kick"));
    wait_on(app, in_window("toggle:Kick"));
    app.click(in_window("button:Export"));
    app.wait_until(in_window("label:Files to come"), "all is written", [](const Part& part) {
        return part.value.find("written") != std::string::npos;
    });
    CHECK(evenflow::engine::read_audio_file(out / "Song Kick.flac").sample_rate() == 44'100);
    CHECK(app.shows(in_window("button:Open folder")));
    app.click(in_window("button:Close"));
    app.wait_gone(window);

    // The choices are as they were, and a file that is there is not lost unasked.
    app.pick_from_menu({"File", "Export..."});
    wait_on(app, in_window("button:Chosen tracks"));
    app.click(in_window("button:Main"));
    wait_on(app, in_window("button:Main"));
    app.click(in_window("button:Export"));
    app.wait_until(in_window("label:Files to come"), "it is written", [](const Part& part) {
        return part.value.find("written") != std::string::npos;
    });
    app.click(in_window("button:Close"));
    app.wait_gone(window);
    app.pick_from_menu({"File", "Export..."});
    app.wait_until(in_window("button:Export"), "can be pressed",
                   [](const Part& part) { return part.enabled; });
    app.click(in_window("button:Export"));
    app.wait_for({"dialog:Replace files?"});
    app.click({"dialog:Replace files?", "button:Cancel"});
    app.wait_gone({"dialog:Replace files?"});
    CHECK(app.shows(in_window("button:Export")));
    app.click(in_window("button:Export"));
    app.click({"dialog:Replace files?", "button:Replace"});
    app.wait_for(in_window("button:Close"));
    app.click(in_window("button:Close"));
    app.wait_gone(window);
}

TEST_CASE("While an export runs, the Project cannot be edited, and Cancel ends it",
          "[ui][UI-136][EXP-12]")
{
    // Long enough that it still runs when the test looks.
    AppWindow app({.prepare = [](const AppWindow& starts) {
        write_long_song(starts.home() / "Song");
    }});
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    app.pick_from_menu({"File", "Export..."});
    app.click(in_window("button:Choose the folder"));
    const auto out = app.home() / "Out";
    std::filesystem::create_directories(out);
    app.answer_chooser("Choose the folder for the files", out);
    app.click(in_window("choice:Sample rate"));
    app.pick({"192 kHz"});
    app.click(in_window("button:Export"));
    app.wait_until(in_window("label:Progress"), "it runs", says_something);
    CHECK(app.shows(in_window("label:Done")));
    app.press("space"); // neither plays nor presses anything
    CHECK_FALSE(app.part({"Transport", "button:Play"}).on);
    app.click(in_window("button:Cancel"));
    app.wait_for(in_window("button:Export")); // the choices are back
    CHECK(std::filesystem::is_empty(out));
    app.click(in_window("button:Cancel"));
    app.wait_gone(window);
}

TEST_CASE("An export with hardware is played once and heard",
          "[ui][EXP-17][EXP-18][EXP-19][serial]")
{
    AppWindow app{{.sound = true, .prepare = write_song_with_gear}};
    open_song(app);
    app.pick_from_menu({"File", "Export..."});
    const Path live = in_window("toggle:In real time");
    app.wait_until(live, "is on", [](const Part& part) { return part.on; });
    CHECK_FALSE(app.part(in_window("choice:Sample rate")).enabled);
    app.click(live);
    app.wait_until(in_window("label:Notes"), "says what will be missing", [](const Part& part) {
        return part.value.find("Bass has sound from hardware") != std::string::npos;
    });
    app.click(live);
    app.wait_until(live, "is on again", [](const Part& part) { return part.on; });
    app.keep_picture("export-in-real-time");

    app.click(in_window("button:Choose the folder"));
    const auto out = app.home() / "Out";
    std::filesystem::create_directories(out);
    app.answer_chooser("Choose the folder for the files", out);
    app.click(in_window("button:Export"));
    app.wait_until(in_window("label:Progress"), "it is heard", [](const Part& part) {
        return part.value.find("can be heard") != std::string::npos;
    });
    app.wait_until(in_window("label:Files to come"), "it is written", [](const Part& part) {
        return part.value.find("written") != std::string::npos;
    });
    CHECK(std::ranges::distance(std::filesystem::directory_iterator(out),
                                std::filesystem::directory_iterator{}) == 1);
    app.click(in_window("button:Close"));
    app.wait_gone(window);
}

TEST_CASE("An export with hardware that was interrupted says so and is done again",
          "[ui][EXP-20][serial]")
{
    AppWindow app{{.sound = true, .prepare = write_song_with_gear}};
    open_song(app);
    app.pick_from_menu({"File", "Export..."});
    app.click(in_window("button:Choose the folder"));
    const auto out = app.home() / "Out";
    std::filesystem::create_directories(out);
    app.answer_chooser("Choose the folder for the files", out);
    app.click(in_window("button:Export"));
    app.wait_until(in_window("label:Done"), "it plays", [](const Part& part) {
        return !part.value.empty() && !part.value.starts_with("0 ");
    });
    app.hold_up(std::chrono::milliseconds(300));
    const Path again = in_window("button:Do it again");
    app.wait_for(again);
    CHECK(app.value(in_window("label:Notes")).find("The sound was interrupted in ")
          != std::string::npos);
    app.keep_picture("export-interrupted");
    app.click(again);
    app.wait_gone(again);
    app.wait_until(in_window("label:Files to come"), "it is written", [](const Part& part) {
        return part.value.find("written") != std::string::npos;
    });
    CHECK(std::ranges::distance(std::filesystem::directory_iterator(out),
                                std::filesystem::directory_iterator{}) == 1);
    app.click(in_window("button:Close"));
    app.wait_gone(window);
}
