// SPDX-License-Identifier: AGPL-3.0-or-later

// The crash-on-command plugins, in both formats (TEST-5, PLG-12). Crashing kills
// the process that hosts the plugin, so each case runs the plugin in a child
// process (the probe) and reads the recorder log back across that boundary, the
// way tests will read it once plugins run in a Sandbox.

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstdlib>
#include <string>

#ifdef _WIN32
#include <process.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifndef EVENFLOW_TEST_PROBE
#error "EVENFLOW_TEST_PROBE must be the path of the probe executable"
#endif

using namespace evenflow::test_plugins;

namespace {

struct ProbeResult
{
    bool survived = false;      // exited normally with status 0
    int exit_code = -1;         // when it exited normally
    int terminating_signal = 0; // when a signal ended it (POSIX)
};

ProbeResult run_probe(Format format, std::string_view slug, const std::string& scenario,
                      bool null_write = false)
{
    std::string command = std::string{"\""} + EVENFLOW_TEST_PROBE + "\" " +
                          (format == Format::clap ? "clap" : "vst3") + " \"" +
                          plugin_bundle(format, slug).string() + "\" " + scenario +
                          (null_write ? " null-write" : "");
#ifdef _WIN32
    command = "\"" + command + "\"";  // cmd.exe strips one pair of outer quotes
#endif
    // Not const: the POSIX wait macros cast its address to int*.
    int status = std::system(command.c_str());
    ProbeResult result;
#ifdef _WIN32
    result.exit_code = status;
    result.survived = status == 0;
#else
    if (WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
        result.survived = result.exit_code == 0;
    } else if (WIFSIGNALED(status)) {
        result.terminating_signal = WTERMSIG(status);
    }
#endif
    return result;
}

std::int64_t this_process_id()
{
#ifdef _WIN32
    return _getpid();
#else
    return ::getpid();
#endif
}

}  // namespace

TEST_CASE("A crash plugin that is not commanded leaves its host running and logs from another process",
          "[test_plugins][crash][TEST-5]")
{
    const auto format = GENERATE(Format::clap, Format::vst3);
    const ScopedLog scoped;

    const ProbeResult result = run_probe(format, "crash", "quiet");
    CHECK(result.survived);

    const auto events = read_recorder_log(scoped.path());
    REQUIRE_FALSE(events.empty());
    CHECK(events.front().kind == "open");
    CHECK(events.front().text("plugin") == "org.evenflow.test.crash");
    // The log was written by the child, not by this process.
    CHECK(events.front().integer("pid") != this_process_id());
    CHECK(events_of_kind(events, "note_on").size() == 1);
    CHECK(events_of_kind(events, "crash").empty());
    CHECK(events.back().kind == "close");
}

TEST_CASE("A crash plugin crashes its host on the crash note or the Crash parameter",
          "[test_plugins][crash][TEST-5][PLG-12]")
{
    const auto format = GENERATE(Format::clap, Format::vst3);
    const auto trigger = GENERATE(as<std::string>{}, "note", "param");
    const auto null_write = GENERATE(false, true);
    CAPTURE(format == Format::clap ? "clap" : "vst3", trigger, null_write);
    const ScopedLog scoped;

    const ProbeResult result = run_probe(format, "crash", "crash-" + trigger, null_write);
    CHECK_FALSE(result.survived);
#ifndef _WIN32
    if (result.terminating_signal != 0) {
        CHECK((result.terminating_signal == SIGABRT || result.terminating_signal == SIGSEGV));
    }
#endif

    // What the plugin received before it died, and why it died, survive in the log.
    const auto events = read_recorder_log(scoped.path());
    const auto crashes = events_of_kind(events, "crash");
    REQUIRE(crashes.size() == 1);
    CHECK(crashes[0].text("trigger") == trigger);
    CHECK(crashes[0].text("mode") == (null_write ? "null_write" : "abort"));
    CHECK(crashes[0].integer("block") == 0);
    if (trigger == "note") {
        const auto notes = events_of_kind(events, "note_on");
        REQUIRE(notes.size() == 1);
        CHECK(notes[0].integer("key") == crash_note_key);
        CHECK(notes[0].integer("offset") == 2);
    } else {
        const auto values = events_of_kind(events, "param_value");
        REQUIRE_FALSE(values.empty());
        CHECK(values.back().integer("param") == param_crash);
        CHECK(values.back().integer("offset") == 4);
    }
    // It never got to close: the process died first.
    CHECK(events_of_kind(events, "close").empty());
}

TEST_CASE("Only the crash plugin crashes: the recorder plugins ignore the crash note and parameter",
          "[test_plugins][crash][TEST-5]")
{
    const auto format = GENERATE(Format::clap, Format::vst3);
    const auto slug = GENERATE(as<std::string>{}, "recorder-instrument", "recorder-effect");
    CAPTURE(format == Format::clap ? "clap" : "vst3", slug);
    const ScopedLog scoped;

    CHECK(run_probe(format, slug, "crash-note").survived);
    CHECK(run_probe(format, slug, "crash-param").survived);
}
