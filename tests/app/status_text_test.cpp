// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/status_text.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>

using namespace evenflow::app;
using namespace std::chrono_literals;

TEST_CASE("The status bar says when the Project was saved", "[app][UI-57]")
{
    CHECK(saved_text(std::nullopt) == "never");
    CHECK(saved_text(0s) == "just now");
    CHECK(saved_text(-5s) == "just now"); // the computer's clock was set back
    CHECK(saved_text(59s) == "just now");
    CHECK(saved_text(60s) == "1 min ago");
    CHECK(saved_text(59min + 59s) == "59 min ago");
    CHECK(saved_text(1h) == "1 h ago");
    CHECK(saved_text(23h + 59min) == "23 h ago");
    CHECK(saved_text(24h) == "1 day ago");
    CHECK(saved_text(80h) == "3 days ago");
}

TEST_CASE("The status bar says whether clock is sent", "[app][UI-57][SYNC-1]")
{
    evenflow::engine::Engine engine;
    CHECK_FALSE(engine.sends_clock());
    engine.set_midi_outputs({{.name = "Synth"}, {.name = "Drums", .sync = true}});
    CHECK(engine.sends_clock());
    engine.set_midi_outputs({{.name = "Synth"}});
    CHECK_FALSE(engine.sends_clock());

    CHECK(clock_sent_text(false, true) == "off");
    CHECK(clock_sent_text(true, true) == "sending");
    CHECK(clock_sent_text(true, false) == "stopped");
}

TEST_CASE("The position is shown as bar, beat and sixteenth", "[app][UI-56]")
{
    using evenflow::engine::ticks_per_quarter_note;
    const evenflow::engine::Meter four_four{};
    CHECK(position_text(0, four_four) == "1.1.1");
    CHECK(position_text(ticks_per_quarter_note / 4 - 1, four_four) == "1.1.1");
    CHECK(position_text(ticks_per_quarter_note / 4, four_four) == "1.1.2");
    CHECK(position_text(ticks_per_quarter_note - 1, four_four) == "1.1.4");
    CHECK(position_text(ticks_per_quarter_note * 9, four_four) == "3.2.1");
}

TEST_CASE("The time left counts what has begun, down to a sixteenth", "[app][UI-70]")
{
    using evenflow::engine::ticks_per_quarter_note;
    using evenflow::engine::TimeSignature;
    const TimeSignature four_four{};
    CHECK(time_left(0, four_four) == "0.0.0");
    CHECK(time_left(1, four_four) == "0.0.0"); // no more than rounding
    CHECK(time_left(ticks_per_quarter_note / 100, four_four) == "0.0.1");
    CHECK(time_left(ticks_per_quarter_note / 3, four_four) == "0.0.2");
    CHECK(time_left(ticks_per_quarter_note - 1, four_four) == "0.1.0");
    CHECK(time_left(ticks_per_quarter_note * 9, four_four) == "2.1.0");
    CHECK(time_left(ticks_per_quarter_note * 9, {.numerator = 3, .denominator = 4}) == "3.0.0");
    CHECK(time_left(ticks_per_quarter_note / 2, {.numerator = 7, .denominator = 8}) == "0.1.0");
}
