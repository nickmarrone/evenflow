// SPDX-License-Identifier: AGPL-3.0-or-later

// The export window (UI-136, EXP-12, EXP-16).

#include "app_window.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <evenflow/engine/audio_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <string>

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
    app.wait_for({"window:Replace files?"});
    app.click({"window:Replace files?", "button:Cancel"});
    app.wait_gone({"window:Replace files?"});
    CHECK(app.shows(in_window("button:Export")));
    app.click(in_window("button:Export"));
    app.click({"window:Replace files?", "button:Replace"});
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
