// SPDX-License-Identifier: AGPL-3.0-or-later

// The status area, and the problems it lists until the user deals with them:
// missing media, linked from each place that offers it, and plugins that crashed.

#include "app_window.hpp"
#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace {

using namespace evenflow::test::ui;
namespace fs = std::filesystem;

const Path tone_slot = {"Grid", "slot:Audio 1, 1"};
const Path bell_slot = {"Grid", "slot:Audio 1, 2"};

const Path no_audio = {"Problems", "line:No audio: JACK: No JACK server is running; "
                                   "ALSA: ALSA found no sound devices"};

// The file chooser's title for a missing file.
std::string chooser_for(const std::string& file)
{
    return "Choose the file for \"" + file + "\"";
}
const std::string folder_chooser = "Choose a folder to search for the missing files";

// The line of the status area with the text.
Path problem(const AppWindow& app, const std::string& text)
{
    wait_problem(app, text);
    const Look look = app.look();
    for (const Part& line : look.find({"Problems", "line:"})) {
        if (line.name.find(text) != std::string::npos) {
            return {"Problems", "line:" + line.name};
        }
    }
    return {};
}

void wait_no_problem(const AppWindow& app, const std::string& text)
{
    app.wait_until("the status area no longer says " + text, [&] {
        const Look look = app.look();
        for (const Part& line : look.find({"Problems", "line:"})) {
            if (line.name.find(text) != std::string::npos) {
                return false;
            }
        }
        return true;
    });
}

void wait_message(const AppWindow& app, const std::string& text)
{
    app.wait_until({"Grid", "Message"}, "says " + text, [&text](const Part& part) {
        return part.value.find(text) != std::string::npos;
    });
}

void wait_offline(const AppWindow& app, const Path& slot)
{
    app.wait_until(slot, "is offline", [](const Part& part) {
        return part.value.find("(offline)") != std::string::npos;
    });
}

// Opens a Project with two clips whose files have gone from it. They are in
// folders of their own beside it: "Found" has both, "Twice" has two different
// files named as the tone is.
void open_with_missing_media(AppWindow& app)
{
    if (app.shows(no_audio)) {
        app.click(no_audio); // which leaves the lines for the files
        app.wait_gone(no_audio);
    }
    const fs::path song = app.home() / "Song";
    const fs::path found = app.home() / "Found";
    const fs::path twice = app.home() / "Twice";
    for (const fs::path& folder : {found, twice / "One", twice / "Two"}) {
        fs::create_directories(folder);
        write_tone(folder / "tone.wav");
    }
    write_tone(twice / "Two" / "tone.wav", 2.0);
    write_tone(found / "bell.wav", 0.5);
    import_file(app, found / "tone.wav", "Audio 1, 1");
    import_file(app, found / "bell.wav", "Audio 1, 2");
    app.press("ctrl+s");
    app.answer_chooser("Save the Project as a new folder", song);
    app.wait_for({"window:Song - Evenflow"});
    fs::remove(song / "media" / "tone.wav");
    fs::remove(song / "media" / "bell.wav");
    app.press("ctrl+o");
    app.answer_chooser("Open a Project folder", song);
    wait_problem(app, "tone.wav");
    wait_offline(app, tone_slot);
    wait_offline(app, bell_slot);
}

} // namespace

TEST_CASE("Missing files are linked from the status area", "[ui][AUD-50][UI-22]")
{
    AppWindow app;
    open_with_missing_media(app);
    app.click(problem(app, "tone.wav"));
    app.pick({"Link \"tone.wav\"..."});
    app.answer_chooser(chooser_for("tone.wav"), app.home() / "Found" / "tone.wav");
    app.wait_value(tone_slot, "tone");
    wait_no_problem(app, "tone.wav");
    wait_offline(app, bell_slot);
}

TEST_CASE("Missing files are searched for in a folder", "[ui][AUD-50][UI-22]")
{
    AppWindow app;
    open_with_missing_media(app);

    SECTION("which has one of each")
    {
        app.click(problem(app, "bell.wav"));
        app.pick({"Search a folder for missing media..."});
        app.answer_chooser(folder_chooser, app.home() / "Found");
        app.wait_value(tone_slot, "tone");
        app.wait_value(bell_slot, "bell");
        wait_message(app, "Linked 2 files");
        wait_no_problem(app, ".wav");
    }
    SECTION("which has several of one and none of the other")
    {
        app.right_click({"Grid", "track:Audio 1"});
        app.pick({"Search a folder for missing media..."});
        app.answer_chooser(folder_chooser, app.home() / "Twice");
        wait_message(app, "1 file needs a choice; not found: \"bell.wav\"");
        app.click(problem(app, "tone.wav"));
        app.pick({"Choose a file for \"tone.wav\" (2 matches)",
                  (app.home() / "Twice" / "Two" / "tone.wav").string()});
        app.wait_value(tone_slot, "tone");
        wait_offline(app, bell_slot);
    }
}

TEST_CASE("The clip view tells why a clip is silent and links its file", "[ui][AUD-50][UI-4]")
{
    AppWindow app;
    open_with_missing_media(app);
    app.click(tone_slot);
    app.wait_until({"Clip", "Waveform", "Offline"}, "names the file", [](const Part& part) {
        return part.value.find("tone.wav") != std::string::npos;
    });
    app.click({"Clip", "Link file..."});
    app.answer_chooser(chooser_for("tone.wav"), app.home() / "Found" / "tone.wav");
    app.wait_value(tone_slot, "tone");
    app.wait_for({"Clip", "Waveform", "Peaks"});
    CHECK_FALSE(app.shows({"Clip", "Link file..."}));

    app.click(bell_slot);
    app.click({"Clip", "Search a folder..."});
    app.answer_chooser(folder_chooser, app.home() / "Found");
    app.wait_value(bell_slot, "bell");
}

TEST_CASE("A clip's menu links its missing file", "[ui][AUD-50]")
{
    AppWindow app;
    open_with_missing_media(app);
    app.right_click(tone_slot);
    app.pick({"Link the missing file..."});
    // One that is too short for the clip is refused.
    app.answer_chooser(chooser_for("tone.wav"), app.home() / "Found" / "bell.wav");
    wait_message(app, "Could not link");
    wait_offline(app, tone_slot);
    app.right_click(tone_slot);
    app.pick({"Link the missing file..."});
    app.answer_chooser(chooser_for("tone.wav"), app.home() / "Found" / "tone.wav");
    app.wait_value(tone_slot, "tone");
}

TEST_CASE("A message is dismissed with a click", "[ui][UI-22]")
{
    AppWindow app;
    app.click(no_audio);
    app.wait_gone(no_audio);
    open_with_missing_media(app);
    app.right_click(problem(app, "tone.wav"));
    wait_no_problem(app, "tone.wav");
    wait_offline(app, tone_slot);
}

TEST_CASE("The status area scrolls when it lists more than it can show", "[ui][UI-22]")
{
    AppWindow app;
    open_with_missing_media(app);
    const Path place = {"Problems", "Place"};
    CHECK_FALSE(app.shows(place));
    fs::create_directories(app.home() / "Empty");
    app.press("ctrl+o");
    app.answer_chooser("Open a Project folder", app.home() / "Empty");
    // The newest comes into sight.
    wait_problem(app, "Could not open the Project");
    app.wait_value(place, "2 to 3 of 3");
    app.scroll({"Problems"}, 1);
    app.wait_value(place, "1 to 2 of 3");
    wait_no_problem(app, "Could not open the Project");
    app.scroll({"Problems"}, -1);
    app.wait_value(place, "2 to 3 of 3");
}

TEST_CASE("A plugin that crashes is listed and reloaded",
          "[ui][PLG-11][PLG-12][UI-22][serial]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    add_midi_track(app);
    widen(app);
    const std::string plugin = "Evenflow Test Crash";
    const Path open_parameters = {"Chain", "component:Instrument", "button:Parameters..."};
    const Path reload = {"Chain", "component:Instrument", "button:Reload"};
    const Path crash = {"window:Parameters", "component:Crash", "slider:Value"};
    choose_instrument(app, plugin + " (CLAP)");

    const auto make_it_crash = [&] {
        app.wait_until(open_parameters, "can be pressed",
                       [](const Part& part) { return part.enabled; });
        app.click(open_parameters);
        app.wait_for(crash);
        app.set(crash, "1");
        wait_problem(app, plugin + " crashed or stopped answering");
        app.close_window("MIDI 1: " + plugin);
        app.wait_gone(crash);
    };
    make_it_crash();
    // Reloaded from the status area, then from the chain.
    app.click(problem(app, plugin));
    wait_no_problem(app, plugin);
    make_it_crash();
    app.click(reload);
    app.wait_until(open_parameters, "can be pressed", [](const Part& part) { return part.enabled; });
    wait_no_problem(app, plugin);
}
