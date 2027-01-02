// SPDX-License-Identifier: AGPL-3.0-or-later

// Projects as files: new, open, save, save as a new folder, recover, collect and
// quit, through the File menu, its shortcuts and the dialogs they open.

#include "app_window.hpp"
#include "material.hpp"
#include "steps.hpp"
#include "../support/text_file.hpp"

#include <evenflow/app/app_preferences.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

namespace {

using namespace evenflow::test::ui;
using evenflow::test::read_text;
namespace fs = std::filesystem;

const std::string open_dialog = "Open a Project folder";
const std::string save_dialog = "Save the Project as a new folder";
const Path tempo = {"Transport", "slider:Tempo"};
const Path save_question = {"dialog:Save changes?"};
const Path recover_question = {"dialog:Recover unsaved changes?"};

void wait_title(const AppWindow& app, const std::string& project)
{
    app.wait_until("the window is titled for " + project, [&] {
        const auto titles = app.window_titles();
        return std::find(titles.begin(), titles.end(), project + " - Evenflow") != titles.end();
    });
}

// Saves it as a new folder, which then holds a document.
void save_as(AppWindow& app, const fs::path& folder)
{
    app.press("ctrl+shift+s");
    app.answer_chooser(save_dialog, folder);
    wait_title(app, folder.filename().string());
    REQUIRE(fs::exists(folder / "project.json"));
}

void open(AppWindow& app, const fs::path& what)
{
    app.press("ctrl+o");
    app.answer_chooser(open_dialog, what);
}

void answer(AppWindow& app, const Path& question, const std::string& button)
{
    app.wait_for(question);
    Path path = question;
    path.push_back("button:" + button);
    app.click(path);
    app.wait_gone(question);
}

void wait_saved(const AppWindow& app, const fs::path& folder, const std::string& before)
{
    app.wait_until("the document is written anew",
                   [&] { return read_text(folder / "project.json") != before; });
}

} // namespace

TEST_CASE("A Project is saved as a new folder, saved again and opened", "[ui][PRJ-1][PRJ-11]")
{
    AppWindow app;
    const fs::path folder = app.home() / "Song";
    const fs::path tone = app.temporary() / "tone.wav";
    write_tone(tone);
    import_file(app, tone, "Audio 1, 1");
    app.enter(tempo, "97");
    // The first Save asks where.
    app.pick_from_menu({"File", "Save"});
    app.answer_chooser(save_dialog, folder);
    wait_title(app, "Song");
    CHECK(fs::exists(folder / "project.json"));
    CHECK(fs::exists(folder / "media" / "tone.wav"));

    // Later ones do not.
    const std::string before = read_text(folder / "project.json");
    app.enter(tempo, "101");
    app.press("ctrl+s");
    wait_saved(app, folder, before);

    app.pick_from_menu({"File", "Save As..."});
    app.answer_chooser(save_dialog, app.home() / "Other");
    wait_title(app, "Other");
    app.enter(tempo, "140");
    app.press("ctrl+s");
    wait_saved(app, app.home() / "Other", read_text(folder / "project.json"));

    // Opened by its folder, and by its document.
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser(open_dialog, folder);
    wait_title(app, "Song");
    app.wait_value(tempo, "101.00 BPM");
    app.wait_value({"Grid", "slot:Audio 1, 1"}, "tone");
    open(app, app.home() / "Other" / "project.json");
    wait_title(app, "Other");
    app.wait_value(tempo, "140.00 BPM");
}

TEST_CASE("A Project is opened again from Open Recent", "[ui][PRJ-57]")
{
    AppWindow app;
    save_as(app, app.home() / "Song");
    save_as(app, app.home() / "Other");
    app.pick_from_menu({"File", "Open Recent", "Song"});
    wait_title(app, "Song");
    // One that is gone says so, and goes from the list.
    fs::remove_all(app.home() / "Other");
    app.pick_from_menu({"File", "Open Recent", "Other"});
    wait_problem(app, "Could not open the Project");
    wait_title(app, "Song");
    app.pick_from_menu({"File", "Open Recent", "Clear the List"});
    app.click({"menu item:File"});
    app.wait_for({"menu:", "menu item:Open Recent"});
    CHECK_FALSE(app.part({"menu:", "menu item:Open Recent"}).enabled);
    app.press("escape");
}

TEST_CASE("New Projects start like the template, until it is forgotten", "[ui][PRJ-58]")
{
    AppWindow app;
    app.enter(tempo, "97");
    app.pick_from_menu({"File", "Template", "Save as Template"});
    app.wait_until("the template is there", [&] {
        return fs::exists(app.settings() / "Template" / "project.json");
    });
    app.enter(tempo, "140");
    app.press("ctrl+n");
    answer(app, save_question, "Don't save");
    app.wait_value(tempo, "97.00 BPM");
    app.pick_from_menu({"File", "Template", "Forget the Template"});
    app.wait_until("it is gone", [&] { return !fs::exists(app.settings() / "Template"); });
    app.press("ctrl+n");
    app.wait_value(tempo, "120.00 BPM");
}

TEST_CASE("Cancelling a chooser leaves the Project as it is", "[ui][PRJ-1][PRJ-11]")
{
    AppWindow app;
    app.enter(tempo, "97");
    app.press("ctrl+s");
    app.click({"window:" + save_dialog, "button:Cancel"});
    app.wait_gone({"window:" + save_dialog});
    app.press("ctrl+o");
    app.click({"window:" + open_dialog, "button:Cancel"});
    app.wait_gone({"window:" + open_dialog});
    wait_title(app, "Untitled");
    CHECK(app.value(tempo) == "97.00 BPM");
}

TEST_CASE("What cannot be opened is refused with a message", "[ui][PRJ-2][UI-22]")
{
    AppWindow app;
    save_as(app, app.home() / "Song");
    app.enter(tempo, "97");
    std::string document = read_text(app.home() / "Song" / "project.json");
    std::string says;
    SECTION("a document of a newer version")
    {
        const std::string version = "\"schema_version\": ";
        const std::size_t at = document.find(version);
        REQUIRE(at != std::string::npos);
        document.insert(at + version.size(), "99");
        says = "newer version";
    }
    SECTION("something else")
    {
        document = "{}\n";
        says = "not an Evenflow Project";
    }
    const fs::path bad = app.home() / "Bad";
    fs::create_directories(bad);
    std::ofstream(bad / "project.json") << document;
    open(app, bad);
    answer(app, save_question, "Don't save");
    wait_problem(app, "Could not open the Project");
    wait_problem(app, says);
    // The one before stays open.
    wait_title(app, "Song");
    CHECK(app.value(tempo) == "97.00 BPM");
}

TEST_CASE("A new Project replaces the open one", "[ui][PRJ-1][PRJ-20][UI-20]")
{
    AppWindow app;
    // Nothing to lose: no question.
    app.pick_from_menu({"File", "New"});
    app.enter(tempo, "97");
    add_midi_track(app);
    app.press("ctrl+n");
    answer(app, save_question, "Cancel");
    CHECK(app.value(tempo) == "97.00 BPM");
    app.press("ctrl+n");
    answer(app, save_question, "Don't save");
    app.wait_value(tempo, "120.00 BPM");
    CHECK_FALSE(app.shows({"Grid", "track:MIDI 1"}));
    CHECK(app.shows({"Grid", "track:Audio 1"}));
    wait_title(app, "Untitled");
    // The media of the one given up are gone with it.
    const auto scratch = std::count_if(
        fs::directory_iterator(app.settings() / "Unsaved"), fs::directory_iterator(),
        [](const auto& entry) { return entry.is_directory(); });
    CHECK(scratch == 1);

    save_as(app, app.home() / "Song");
    app.press("ctrl+n");
    wait_title(app, "Untitled");
}

TEST_CASE("Quitting asks about unsaved changes", "[ui][PRJ-20]")
{
    AppWindow app;
    const fs::path folder = app.home() / "Song";
    app.enter(tempo, "97");
    app.press("ctrl+q");
    answer(app, save_question, "Cancel");
    CHECK(app.shows({"Transport"}));

    SECTION("saving them")
    {
        app.pick_from_menu({"File", "Quit"});
        answer(app, save_question, "Save");
        app.answer_chooser(save_dialog, folder);
        app.restart_after_quit();
        wait_title(app, "Untitled");
        open(app, folder);
        app.wait_value(tempo, "97.00 BPM");
    }
    SECTION("giving them up, with the window's close button")
    {
        save_as(app, folder);
        app.enter(tempo, "140");
        app.close_window("Song - Evenflow");
        answer(app, save_question, "Don't save");
        app.restart_after_quit();
        open(app, folder);
        app.wait_value(tempo, "97.00 BPM");
    }
}

TEST_CASE("A number still being typed counts when the user saves or quits",
          "[ui][PRJ-10][PRJ-20][UI-21]")
{
    AppWindow app;
    const fs::path folder = app.home() / "Song";
    app.enter(tempo, "97");
    save_as(app, folder);
    const std::string before = read_text(folder / "project.json");
    app.click(tempo);
    app.wait_for({"Transport", "slider:Tempo", "ignored:", "editor:"});
    app.press("ctrl+a");
    app.type("140");

    SECTION("saving")
    {
        app.press("ctrl+s");
        wait_saved(app, folder, before);
        app.wait_value(tempo, "140.00 BPM");
        open(app, folder);
        app.wait_value(tempo, "140.00 BPM");
    }
    SECTION("quitting")
    {
        app.press("ctrl+q");
        answer(app, save_question, "Cancel");
        CHECK(app.value(tempo) == "140.00 BPM");
    }
    SECTION("the window's close button")
    {
        app.close_window("Song - Evenflow");
        answer(app, save_question, "Cancel");
        CHECK(app.value(tempo) == "140.00 BPM");
    }
}

TEST_CASE("A Project is recovered after a crash", "[ui][PRJ-20][PRJ-21][PRJ-22]")
{
    AppWindow app{{.prepare = [](const AppWindow& about) {
        evenflow::app::AppPreferences preferences;
        preferences.autosave_interval = std::chrono::seconds(15);
        std::ofstream(about.settings() / "preferences.conf")
            << evenflow::app::to_text(preferences);
    }}};
    const fs::path folder = app.home() / "Song";
    app.enter(tempo, "97");
    save_as(app, folder);
    const std::string saved = read_text(folder / "project.json");
    app.enter(tempo, "140");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(40);
    while (!fs::exists(folder / "autosave" / "project.json")
           && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    REQUIRE(fs::exists(folder / "autosave" / "project.json"));
    app.crash_and_restart();
    CHECK(read_text(folder / "project.json") == saved);

    open(app, folder);
    answer(app, recover_question, "Cancel");
    wait_title(app, "Untitled");

    open(app, folder);
    answer(app, recover_question, "Open saved");
    wait_title(app, "Song");
    app.wait_value(tempo, "97.00 BPM");

    open(app, folder);
    answer(app, recover_question, "Show both");
    app.wait_value(tempo, "97.00 BPM");
    app.wait_until("the recovery folder is shown", [&] {
        return app.opened_outside().find("autosave") != std::string::npos
               || app.opened_outside().find("Song") != std::string::npos;
    });

    open(app, folder);
    answer(app, recover_question, "Restore");
    app.wait_value(tempo, "140.00 BPM");
    // It is not the saved one until it is saved.
    app.press("ctrl+s");
    wait_saved(app, folder, saved);
    open(app, folder);
    app.wait_value(tempo, "140.00 BPM");
    CHECK_FALSE(app.shows(recover_question));
}

TEST_CASE("Files referenced in place are collected into the Project", "[ui][PRJ-4][PRJ-12]")
{
    AppWindow app{{.prepare = [](const AppWindow& about) {
        evenflow::app::AppPreferences preferences;
        preferences.reference_media_in_place = true;
        std::ofstream(about.settings() / "preferences.conf")
            << evenflow::app::to_text(preferences);
    }}};
    const fs::path folder = app.home() / "Song";
    const fs::path tone = app.temporary() / "tone.wav";
    write_tone(tone);
    import_file(app, tone, "Audio 1, 1");
    save_as(app, folder);
    CHECK_FALSE(fs::exists(folder / "media" / "tone.wav"));
    app.pick_from_menu({"File", "Collect Files Into Project"});
    app.wait_until("the file is in the Project",
                   [&] { return fs::exists(folder / "media" / "tone.wav"); });
    app.press("ctrl+s");
    app.wait_until("the document refers to it", [&] {
        return read_text(folder / "project.json").find("media/tone.wav") != std::string::npos;
    });
}

TEST_CASE("Unused files are listed, ticked and moved to the trash", "[ui][PRJ-51]")
{
    AppWindow app;
    app.pick_from_menu({"File", "Remove Unused Files..."});
    const auto there = [](const std::string& part) {
        return Path{"window:Remove unused files", part};
    };
    app.wait_value(there("label:About the files"), "Everything in the Project's media folder is used.");
    CHECK_FALSE(app.part(there("button:Move to trash")).enabled);
    app.click(there("button:Close"));
    app.wait_until("the window is gone", [&] { return app.window_titles().size() == 1; });

    // Two that nothing uses, in a Project of its own.
    save_as(app, app.home() / "Song");
    const std::filesystem::path media = app.home() / "Song" / "media";
    std::filesystem::create_directories(media);
    std::ofstream(media / "old take.wav") << std::string(1'500'000, 'x');
    std::ofstream(media / "older take.wav") << std::string(2'000, 'x');
    app.pick_from_menu({"File", "Remove Unused Files..."});
    app.wait_value(there("label:About the files"), "Tick what is to go.");
    app.click(there("media/old take.wav, 1.5 MB"));
    app.wait_value(there("label:About the files"), "1 file, 1.5 MB");
    app.wait_for(there("media/old take.wav, 1.5 MB, ticked"));
    app.keep_picture("unused-files");
    app.click(there("button:Tick all"));
    app.wait_value(there("label:About the files"), "2 files, 1.5 MB");
    app.click(there("button:Tick none"));
    app.wait_value(there("label:About the files"), "Tick what is to go.");
    app.click(there("media/old take.wav, 1.5 MB"));
    app.click(there("button:Move to trash"));
    // Where the system has no trash for the test's folder it asks first.
    app.wait_until("it is gone, or asked about", [&] {
        return !std::filesystem::exists(media / "old take.wav")
               || app.shows(there("button:Delete for good"));
    });
    if (std::filesystem::exists(media / "old take.wav")) {
        app.click(there("button:Keep them"));
        app.wait_value(there("label:About the files"), "1 file, 1.5 MB");
        app.click(there("button:Move to trash"));
        app.click(there("button:Delete for good"));
    }
    app.wait_until("it is gone", [&] { return !std::filesystem::exists(media / "old take.wav"); });
    CHECK(std::filesystem::exists(media / "older take.wav"));
    app.wait_gone(there("media/old take.wav, 1.5 MB, ticked"));
}
