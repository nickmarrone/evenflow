// SPDX-License-Identifier: AGPL-3.0-or-later

// The report a crash leaves (UI-39), from a program that crashes on purpose.

#include "../support/processes.hpp"

#include <evenflow/app/crash_handler.hpp>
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

namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;
using namespace evenflow::test;
using Catch::Matchers::ContainsSubstring;

struct Crash {
    int exit_code = 0;
    std::string report;
};

Crash crash(const std::string& how)
{
    if constexpr (EVENFLOW_SANITIZED) {
        SKIP("a sanitizer takes the signals for itself");
    }
    const support::TempFolder folder("crash");
    const fs::path reports = folder.path() / "reports";
    support::ChildProcess probe({.program = EVENFLOW_CRASH_PROBE,
                                 .args = {reports.string(), how},
                                 .working_folder = folder.path(),
                                 .environment = {},
                                 .log = folder.path() / "log",
                                 .hold_stdin = false});
    REQUIRE(probe.wait_for_exit(20s));
    const auto report = evenflow::app::CrashReports(reports).waiting();
    REQUIRE(report);
    std::ifstream in(*report, std::ios::binary);
    return {probe.exit_code().value(), {std::istreambuf_iterator<char>(in), {}}};
}

// What a build with the same id would name: the probe reads its own report nowhere, so
// the test pretends to be it.
std::string placed(std::string report)
{
    const std::size_t id = report.find("Build id: ");
    REQUIRE(id != std::string::npos);
    const std::size_t end = report.find('\n', id);
    // This program's own id, from a report that names it.
    report.replace(id, end - id, "Build id: " + evenflow::app::own_build_id());
    return evenflow::app::with_places(report, EVENFLOW_CRASH_PROBE);
}

// From "The thread that crashed" to the next thread or part.
std::string crashed_thread(const std::string& report)
{
    const std::size_t from = report.find("The thread that crashed:");
    REQUIRE(from != std::string::npos);
    return report.substr(from, report.find("\nThe others:", from) - from);
}

} // namespace

TEST_CASE("A crash on any thread leaves a report that names the function", "[app][UI-39]")
{
    SECTION("the first thread")
    {
        const Crash crashed = crash("first");
        CHECK(crashed.exit_code == 128 + SIGSEGV); // as it would have ended without
        const std::string report = placed(crashed.report);
        INFO(report);
        CHECK_THAT(report, ContainsSubstring("SIGSEGV"));
        CHECK_THAT(crashed_thread(report), ContainsSubstring("crash_probe::write_nowhere()"));
        CHECK_THAT(crashed_thread(report), ContainsSubstring("main"));
        // The others are there too, one busy and one asleep.
        CHECK_THAT(report, ContainsSubstring("probe audio"));
        CHECK_THAT(report, ContainsSubstring("crash_probe::audio_part()"));
        CHECK_THAT(report, ContainsSubstring("probe worker"));
        CHECK_THAT(report, ContainsSubstring("crash_probe::worker_part()"));
        CHECK_THAT(report, ContainsSubstring("End of the report"));
        CHECK_THAT(report, ContainsSubstring("Version: probe"));
        CHECK_THAT(report, !ContainsSubstring("an older state"));
    }
    SECTION("the audio thread")
    {
        const std::string report = placed(crash("audio").report);
        INFO(report);
        CHECK_THAT(crashed_thread(report), ContainsSubstring("probe audio"));
        CHECK_THAT(crashed_thread(report), ContainsSubstring("crash_probe::audio_part()"));
    }
    SECTION("a worker, by an exception nobody caught")
    {
        const Crash crashed = crash("worker");
        CHECK(crashed.exit_code == 128 + SIGABRT);
        const std::string report = placed(crashed.report);
        INFO(report);
        CHECK_THAT(crashed_thread(report), ContainsSubstring("probe worker"));
        CHECK_THAT(crashed_thread(report), ContainsSubstring("crash_probe::worker_part()"));
        CHECK_THAT(report, ContainsSubstring("runtime_error"));
        // What it says can name a file.
        CHECK_THAT(evenflow::app::report_text(report, false), !ContainsSubstring("Secret Song"));
        CHECK_THAT(evenflow::app::report_text(report, true), ContainsSubstring("Secret Song"));
    }
}

TEST_CASE("A crash is reported when the stack is used up", "[app][UI-39]")
{
    const std::string report = placed(crash("stack").report);
    INFO(report);
    CHECK_THAT(crashed_thread(report), ContainsSubstring("crash_probe::fill_the_stack"));
}

TEST_CASE("A thread that does not answer holds up no report", "[app][UI-39]")
{
    const auto start = std::chrono::steady_clock::now();
    const std::string report = placed(crash("deaf").report);
    INFO(report);
    CHECK(std::chrono::steady_clock::now() - start < 5s);
    CHECK_THAT(report, ContainsSubstring("no answer"));
    CHECK_THAT(report, ContainsSubstring("End of the report"));
}

TEST_CASE("A crash is reported on a thread that is being cancelled", "[app][UI-39]")
{
    // PipeWire's libjack cancels its threads. Writing the report waits, and must not end one.
    const Crash crashed = crash("cancelled");
    CHECK(crashed.exit_code == 128 + SIGSEGV);
    const std::string report = placed(crashed.report);
    INFO(report);
    CHECK_THAT(crashed_thread(report), ContainsSubstring("crash_probe::cancelled_part()"));
    CHECK_THAT(report, ContainsSubstring("End of the report"));
}

TEST_CASE("A report of another build gives places and no functions of it", "[app][UI-39]")
{
    const std::string report =
        evenflow::app::with_places(crash("first").report, EVENFLOW_CRASH_PROBE);
    INFO(report);
    CHECK_THAT(crashed_thread(report), ContainsSubstring("evenflow_crash_probe+0x"));
    CHECK_THAT(report, !ContainsSubstring("write_nowhere"));
    // Nor where anything lies on this computer.
    CHECK_THAT(evenflow::app::report_text(report, true),
               !ContainsSubstring(fs::path(EVENFLOW_CRASH_PROBE).parent_path().string()));
}
