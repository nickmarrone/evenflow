// SPDX-License-Identifier: AGPL-3.0-or-later

// The status bar, and the problems it lists until the user deals with them:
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

const std::string no_audio = "No audio: JACK: No JACK server is running";

// The file chooser's title for a missing file.
std::string chooser_for(const std::string& file)
{
    return "Choose the file for \"" + file + "\"";
}
const std::string folder_chooser = "Choose a folder to search for the missing files";

// A button of a problem in the list.
Path in(Path problem, const std::string& button)
{
    problem.push_back("button:" + button);
    return problem;
}

void wait_message(const AppWindow& app, const std::string& text)
{
    app.wait_until({"Status bar", "Message"}, "says " + text, [&text](const Part& part) {
        return part.value.find(text) != std::string::npos;
    });
}

void wait_offline(const AppWindow& app, const Path& slot)
{
    app.wait_until(slot, "is offline", [](const Part& part) {
        return part.value.find("(offline)") != std::string::npos;
    });
}

// Opens a Project with two clips whose files, or those of `gone`, have gone from it. They are in
// folders of their own beside it: "Found" has both, "Twice" has two different
// files named as the tone is.
void open_with_missing_media(AppWindow& app,
                             const std::vector<std::string>& gone = {"tone.wav", "bell.wav"})
{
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
    for (const std::string& file : gone) {
        fs::remove(song / "media" / file);
    }
    app.press("ctrl+o");
    app.answer_chooser("Open a Project folder", song);
    wait_problem(app, gone.front());
    for (const std::string& file : gone) {
        wait_offline(app, file == "tone.wav" ? tone_slot : bell_slot);
    }
}

} // namespace

TEST_CASE("Missing files are linked from the list of problems", "[ui][AUD-50][UI-22]")
{
    AppWindow app;
    open_with_missing_media(app);
    app.click(in(problem(app, "tone.wav"), "Link file..."));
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
        app.click(in(problem(app, "bell.wav"), "Search a folder..."));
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
        // The clip's menu offers them, and so does the problem.
        app.right_click(tone_slot);
        app.wait_for({"menu item:Choose a file for \"tone.wav\" (2 matches)"});
        app.press("escape");
        app.wait_gone({"menu item:Choose a file for \"tone.wav\" (2 matches)"});
        app.click(in(problem(app, "tone.wav"), "Link file..."));
        app.pick({"Another file..."});
        app.answer_chooser(chooser_for("tone.wav"), app.home() / "Found" / "bell.wav");
        wait_message(app, "Could not link"); // it is too short
        app.click(in(problem(app, "tone.wav"), "Link file..."));
        app.pick({(app.home() / "Twice" / "Two" / "tone.wav").string()});
        app.wait_value(tone_slot, "tone");
        wait_offline(app, bell_slot);
        // And one by one, from the menu of any track.
        app.right_click({"Grid", "track:Audio 1"});
        app.pick({"Link \"bell.wav\"..."});
        app.answer_chooser(chooser_for("bell.wav"), app.home() / "Found" / "bell.wav");
        app.wait_value(bell_slot, "bell");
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

TEST_CASE("The list of problems opens when asked, and each is dismissed", "[ui][UI-22][UI-58]")
{
    AppWindow app;
    const Path problems{"Status bar", "button:Problems"};
    const Path worst{"Status bar", "Worst problem"};
    app.wait_until(worst, "says so",
                   [](const Part& part) { return part.value.starts_with("No audio: "); });
    open_with_missing_media(app);
    // Three by now, and nothing opened by itself.
    app.wait_until(worst, "names a file",
                   [](const Part& part) { return part.value.find(".wav") != std::string::npos; });
    CHECK_FALSE(app.shows(problem_list));

    app.click(problems);
    app.wait_value({"Problem list", "Heading"}, "3 problems, the worst first");
    // The line of the keyboard is around the list only if a key opened it (UI-63).
    const Part list = app.part({"Problem list"});
    const Point beside{list.x - 4, list.y + list.height / 2};
    CHECK(app.colour_at(beside) != "f4e04d");
    app.click(problems); // which closes it, too
    app.wait_gone(problem_list);
    app.click(problems);
    app.wait_for(problem_list);
    app.press("escape");
    app.wait_gone(problem_list);

    // The missing files first, then the others.
    const Part file = app.part(problem(app, "tone.wav"));
    const Part audio = app.part(problem(app, no_audio));
    CHECK(file.y < audio.y);
    app.click(in(problem(app, "tone.wav"), "Dismiss"));
    app.wait_value({"Problem list", "Heading"}, "2 problems, the worst first");
    CHECK_FALSE(find_problem(app, "tone.wav"));
    wait_offline(app, tone_slot); // it is still missing
    app.click(in(problem(app, "bell.wav"), "Dismiss"));
    app.wait_value({"Problem list", "Heading"}, "1 problem");

    app.click(in(problem(app, no_audio), "Settings..."));
    app.wait_for({"window:Settings"});
    app.close_window("Settings");
    app.click(in(problem(app, no_audio), "Dismiss"));
    // Nothing is left in it.
    app.wait_gone(problem_list);
    app.wait_until(problems, "is not in use", [](const Part& part) { return !part.enabled; });
}

TEST_CASE("The status bar says how the app does", "[ui][UI-2][UI-57]")
{
    AppWindow app;
    const auto shown = [&](const std::string& figure) {
        return app.value({"Status bar", figure});
    };
    CHECK(shown("Clock out") == "off");
    CHECK(shown("Dropouts") == "0");
    CHECK(shown("CPU load").ends_with("%"));
    CHECK(shown("Saved") == "never");
    CHECK(shown("Audio") == "No audio");
    app.press("ctrl+s");
    app.answer_chooser("Save the Project as a new folder", app.home() / "Song");
    app.wait_value({"Status bar", "Saved"}, "just now");
    app.click({"Status bar", "Settings..."});
    app.wait_for({"window:Settings"});
}

TEST_CASE("A crash and a missing file are both listed and dealt with while another track plays",
          "[ui][UI-58][PLG-12][AUD-50][acceptance][scenario-26][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    open_with_missing_media(app, {"bell.wav"});
    app.choose({"Transport", "Launch quantization"}, "None");
    launch(app, tone_slot);
    const auto plays = [&] {
        const Part meter = app.part({"Mixer", "Audio 1 level", "meter:Peak"});
        return app.part(tone_slot).on && meter.value.find("-inf") == std::string::npos;
    };
    app.wait_until("the other track plays", plays);

    add_midi_track(app);
    const std::string plugin = "Evenflow Test Crash";
    const Path open_parameters = {"Chain", "component:Instrument", "button:Parameters..."};
    const Path crash = {"window:Parameters", "component:Crash", "slider:Value"};
    choose_instrument(app, plugin + " (CLAP)");
    app.wait_until(open_parameters, "can be pressed", [](const Part& part) { return part.enabled; });
    app.click(open_parameters);
    app.wait_for(crash);
    app.set(crash, "1");
    app.wait_until({"Status bar", "Worst problem"}, "names the plugin", [&](const Part& part) {
        return part.value.find(plugin + " crashed") != std::string::npos;
    });
    CHECK_FALSE(app.shows(problem_list)); // nothing opens by itself
    CHECK(plays());
    app.close_window("MIDI 1: " + plugin);

    const Path crashed = problem(app, plugin);
    const Path missing = problem(app, "bell.wav");
    CHECK(app.part(crashed).y < app.part(missing).y);
    app.click(in(missing, "Link file..."));
    app.answer_chooser(chooser_for("bell.wav"), app.home() / "Found" / "bell.wav");
    app.wait_value(bell_slot, "bell");
    // The list gets shorter from its top: until then "Reload" is about to move.
    wait_no_problem(app, "bell.wav");
    CHECK(plays());
    app.click(in(problem(app, plugin), "Reload"));
    wait_no_problem(app, plugin);
    CHECK(plays());
}

TEST_CASE("A plugin that crashes is listed and reloaded",
          "[ui][PLG-11][PLG-12][UI-22][sound]")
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
    // Reloaded from the list, then from the chain.
    app.click(in(problem(app, plugin), "Reload"));
    wait_no_problem(app, plugin);
    if (app.shows(problem_list)) {
        app.click({"Problem list", "Close"});
        app.wait_gone(problem_list);
    }
    make_it_crash();
    app.click(reload);
    app.wait_until(open_parameters, "can be pressed", [](const Part& part) { return part.enabled; });
    wait_no_problem(app, plugin);
}
