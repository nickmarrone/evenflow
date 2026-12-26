// SPDX-License-Identifier: AGPL-3.0-or-later

// The report about a crash, offered at the next start (UI-39), and the one asked for
// from the menu (UI-40).

#include "app_window.hpp"
#include "steps.hpp"
#include "../support/text_file.hpp"

#include <evenflow/app/crash_report.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

namespace {

using namespace evenflow::test::ui;
using evenflow::test::read_text;
namespace fs = std::filesystem;
using Catch::Matchers::ContainsSubstring;

const Path window = {"window:Report"};
const Path text = {"window:Report", "Report"};
const Path names = {"window:Report", "toggle:Include the names of folders, files and tracks"};
const Path doing = {"window:Report", "editor:What were you doing?"};
const Path broken = {"window:Report", "editor:What is broken?"};
const Path save = {"window:Report", "button:Save report..."};

// A signal no thread asked for, on the thread that has the window.
void crash_and_restart(AppWindow& app)
{
    REQUIRE(::kill(app.process().pid(), SIGSEGV) == 0);
    REQUIRE(app.process().wait_for_exit(std::chrono::seconds(20)));
    CHECK(app.process().exit_code() == 128 + SIGSEGV);
    app.crash_and_restart(); // has nothing left to end
}

} // namespace

TEST_CASE("The report of a crash is offered at the next start and saved", "[ui][UI-39]")
{
    if constexpr (EVENFLOW_SANITIZED) {
        SKIP("a sanitizer takes the signals for itself");
    }
    AppWindow app;
    app.click({"Mixer", "Audio 1 mute"}); // a last action
    wait_on(app, {"Mixer", "Audio 1 mute"});
    // The app looks for new actions every 30 ms, and nothing in the window says that it has.
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    crash_and_restart(app);
    app.wait_for(window);
    app.wait_until({"window:Report", "About the report"}, "says what it is", says_something);
    const std::string shown = app.value(text);
    INFO(shown);
    CHECK_THAT(shown, ContainsSubstring("SIGSEGV"));
    // A function of the app, by its name. Struck deep in painting, it does not get to main().
    CHECK_THAT(shown, ContainsSubstring("main") || ContainsSubstring("evenflow::app::"));
    CHECK_THAT(shown, ContainsSubstring("Mute"));
    CHECK_THAT(shown, ContainsSubstring("End of the report"));
    CHECK_THAT(shown, !ContainsSubstring(app.home().string()));

    // Space and Return write, and do not play or launch.
    app.click(doing);
    app.type("Moving a clip");
    app.press("return");
    app.type("to Bass");
    app.click(broken);
    app.type("No sound");
    app.wait_value(broken, "No sound");
    CHECK_FALSE(app.part({"Transport", "button:Play"}).on);
    const fs::path file = app.home() / "crash.txt";
    app.click(save);
    app.answer_chooser("Save the report", file);
    app.wait_gone(window);
    CHECK(read_text(file) == evenflow::app::with_answers("Moving a clip\nto Bass", "No sound", shown));

    // Dealt with: not offered again.
    app.crash_and_restart();
    CHECK_FALSE(app.shows(window));

    // Closing it deals with it too.
    crash_and_restart(app);
    app.wait_for(window);
    app.click({"window:Report", "button:Close"});
    app.wait_gone(window);
    app.crash_and_restart();
    CHECK_FALSE(app.shows(window));
}

TEST_CASE("A report is exported without a crash", "[ui][UI-40]")
{
    AppWindow app;
    app.right_click({"Grid", "track:Audio 1"});
    app.pick({"Rename track..."});
    app.wait_for({"Grid", "editor:Name"});
    app.type("Secret");
    app.press("return");
    app.wait_for({"Grid", "track:Secret"});
    app.pick_from_menu({"File", "Export Report..."});
    app.wait_for(window);
    const std::string shown = app.value(text);
    INFO(shown);
    CHECK_THAT(shown, ContainsSubstring("Version: "));
    CHECK_THAT(shown, ContainsSubstring("audio device"));
    // The message of the problem can hold names: only if asked for.
    CHECK_THAT(shown, ContainsSubstring("Rename Track"));
    CHECK_THAT(shown, !ContainsSubstring("Secret"));
    CHECK_THAT(shown, ContainsSubstring("Left out: 1 line"));
    app.click(names);
    app.wait_until(text, "leaves nothing out", [](const Part& part) {
        return part.value.find("Left out") == std::string::npos;
    });
    const std::string with_names = app.value(text);
    const fs::path file = app.home() / "report.txt";
    app.click(save);
    app.answer_chooser("Save the report", file);
    app.wait_gone(window);
    CHECK(read_text(file) == evenflow::app::with_answers("", "", with_names));
}
