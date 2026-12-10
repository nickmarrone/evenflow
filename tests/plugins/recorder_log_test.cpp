// SPDX-License-Identifier: AGPL-3.0-or-later

// The recorder log: the format the test plugins write and the tests read back
// (TEST-5). The writer lives in the plugins (header-only); the reader in the
// host support library.

#include "common/recorder_log.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <string_view>

using namespace evenflow::test_plugins;

TEST_CASE("A recorder log round-trips integers, reals and text", "[test_plugins][TEST-5]")
{
    const ScopedLog scoped;
    {
        RecorderLog log("org.example.test", "clap");
        REQUIRE(log.enabled());
        log.begin_block(64);
        log.event("note_on", {{"offset", std::int64_t{17}},
                              {"note_id", std::int64_t{-1}},
                              {"velocity", 0.1},
                              {"label", std::string_view{"hello"}}});
        log.end_block();
    }

    const auto events = read_recorder_log(scoped.path());
    REQUIRE(events.size() >= 3);  // open, note_on, close

    CHECK(events.front().kind == "open");
    CHECK(events.front().text("format") == "clap");
    CHECK(events.back().kind == "close");

    const auto notes = events_of_kind(events, "note_on");
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].text("plugin") == "org.example.test");
    CHECK(notes[0].integer("offset") == 17);
    CHECK(notes[0].integer("note_id") == -1);
    CHECK(notes[0].integer("block") == 0);
    CHECK(notes[0].integer("frames") == 64);
    CHECK(notes[0].real("velocity") == 0.1);  // exact: written with 17 digits
    CHECK(notes[0].text("label") == "hello");
}

TEST_CASE("A recorder log without the environment variable records nothing",
          "[test_plugins][TEST-5]")
{
    const ScopedLog scoped{ScopedLog::Mode::unset};
    RecorderLog log("org.example.test", "vst3");
    CHECK_FALSE(log.enabled());
    log.begin_block(8);
    log.event("note_on", {{"offset", std::int64_t{0}}});
    log.end_block();
    CHECK_FALSE(std::filesystem::exists(scoped.path()));
}

TEST_CASE("Several instances append to the same log, told apart by instance",
          "[test_plugins][TEST-5]")
{
    const ScopedLog scoped;
    RecorderLog first("org.example.test", "clap");
    RecorderLog second("org.example.test", "clap");
    first.event("ping", {});
    first.end_block();
    second.event("ping", {});
    second.end_block();

    const auto pings = events_of_kind(read_recorder_log(scoped.path()), "ping");
    REQUIRE(pings.size() == 2);
    CHECK(pings[0].integer("instance") != pings[1].integer("instance"));
}

TEST_CASE("Reading a log that does not exist gives no events", "[test_plugins][TEST-5]")
{
    CHECK(read_recorder_log("/nonexistent/evenflow-test-plugin.log").empty());
}
