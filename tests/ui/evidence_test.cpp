// SPDX-License-Identifier: AGPL-3.0-or-later

// What a failed test of the window leaves. The last ones let a test fail, in a run of its own.

#include "app_window.hpp"
#include "evidence.hpp"

#include "../support/processes.hpp"
#include "../support/text_file.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::test;
using namespace evenflow::test::ui;
namespace fs = std::filesystem;

namespace {

std::vector<fs::path> in(const fs::path& folder)
{
    std::vector<fs::path> found;
    if (fs::exists(folder)) {
        for (const auto& each : fs::directory_iterator(folder)) {
            found.push_back(each.path());
        }
    }
    std::ranges::sort(found);
    return found;
}

} // namespace

TEST_CASE("The steps of a test are told with their times and what they saw last", "[harness]")
{
    support::TempFolder root{"evidence"};
    Evidence evidence(root.path());
    evidence.begin("One");
    {
        const auto outer = evidence.step("choose \"Filter\"");
        const auto inner = evidence.step("click \"Filter\"");
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const auto waits = evidence.step("wait for 12 dB");
    evidence.saw("6 dB");
    evidence.saw("9 dB");
    const std::string told = evidence.steps();
    CAPTURE(told);
    CHECK(std::ranges::count(told, '\n') == 3);
    CHECK(told.find("  choose \"Filter\"\n") != std::string::npos);
    CHECK(told.find("    click \"Filter\"\n") != std::string::npos);
    CHECK(told.find("not done  wait for 12 dB  [saw 9 dB]\n") != std::string::npos);
    CHECK(told.find("6 dB") == std::string::npos);

    evidence.begin("Two");
    CHECK(evidence.steps().empty());
}

TEST_CASE("Each failed run has a folder, the last five stay, and what cannot be kept costs only itself",
          "[harness]")
{
    support::TempFolder root{"evidence"};
    Evidence evidence(root.path());
    int asked = 0;
    evidence.set_source([&] {
        ++asked;
        return std::vector<Evidence::Writer>{
            [](const fs::path&) { throw std::runtime_error("there is no screen"); },
            [&](const fs::path& folder) {
                support::write_file(folder / "app.log", "run " + std::to_string(asked));
            }};
    });
    for (int run = 1; run <= 7; ++run) {
        evidence.begin("It goes, and comes");
        const auto step = evidence.step("click");
        const auto folder = evidence.keep("the first");
        REQUIRE(folder);
        CHECK(evidence.keep("the second") == folder); // the same run
        CHECK(asked == run);
        const std::string steps = read_text(*folder / "steps.txt");
        CHECK(steps.find("the first\nthe second\n") != std::string::npos);
        CHECK(steps.find("click") != std::string::npos);
        CHECK(read_text(*folder / "lacks.txt").find("there is no screen") != std::string::npos);
    }
    const auto runs = in(root.path() / "It-goes--and-comes");
    REQUIRE(runs.size() == Evidence::runs_kept);
    CHECK(read_text(runs.front() / "app.log") == "run 3");
    CHECK(read_text(runs.back() / "app.log") == "run 7");
}

// Started by the test below, each in a run of its own.
TEST_CASE("It is lost at its start", "[.fails][ui]")
{
    AppWindow app({.program = "/bin/false"});
}

TEST_CASE("It does not show what is waited for", "[.fails][ui]")
{
    AppWindow app;
    app.click({"Transport", "button:Play"});
    FAIL("as it should");
}

TEST_CASE("The app gets stuck", "[.fails][ui]")
{
    AppWindow app({.patience = std::chrono::seconds(2)});
    app.stop_for_good();
    app.press("escape");
}

TEST_CASE("A test that fails leaves what there was, also when the app is lost at its start",
          "[ui]")
{
    support::TempFolder root{"evidence"};
    const auto run = [&](const std::string& test) {
        std::vector<std::string> environment{"EVENFLOW_UI_FAILURES=" + root.path().string()};
        for (const char* const name : {"PATH", "HOME", "EVENFLOW_XVFB", "TMPDIR"}) {
            if (const char* const value = std::getenv(name)) {
                environment.push_back(std::string(name) + "=" + value);
            }
        }
        support::ChildProcess process({.program = fs::read_symlink("/proc/self/exe"),
                                       .args = {test},
                                       .working_folder = root.path(),
                                       .environment = environment,
                                       .log = root.path() / "run.log",
                                       .hold_stdin = false});
        REQUIRE(process.wait_for_exit(std::chrono::seconds(120)));
        return process.exit_code();
    };
    constexpr int all_skipped = 4;
    const auto code = run("It is lost at its start");
    if (code == all_skipped) {
        SKIP("the window cannot be tested here");
    }
    CHECK(code != 0);
    const auto lost = in(root.path() / "It-is-lost-at-its-start");
    REQUIRE(lost.size() == 1);
    CHECK(fs::exists(lost[0] / "screen.png"));
    CHECK(fs::exists(lost[0] / "app.log"));
    CHECK(read_text(lost[0] / "steps.txt").find("start the app") != std::string::npos);

    CHECK(run("It does not show what is waited for") != 0);
    const auto failed = in(root.path() / "It-does-not-show-what-is-waited-for");
    REQUIRE(failed.size() == 1);
    CHECK(read_text(failed[0] / "parts.txt").find("Transport") != std::string::npos);
    CHECK(read_text(failed[0] / "steps.txt").find("click \"Transport\" > \"button:Play\"")
          != std::string::npos);

    // It fails at the step that does not get done, not at the one after.
    CHECK(run("The app gets stuck") != 0);
    const std::string told = read_text(root.path() / "run.log");
    CAPTURE(told);
    CHECK(told.find("the last step is not handled, and it does not answer") != std::string::npos);
    CHECK(told.find("press escape") != std::string::npos);
}
