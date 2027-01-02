// SPDX-License-Identifier: AGPL-3.0-or-later

// The rules for a clip's start, end and loop, and how they are written
// (AUD-40, AUD-41, AUD-11, MID-10, UI-4, UI-21): no window, no engine.

#include <evenflow/app/clip_region.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace region = evenflow::app::clip_region;
using evenflow::engine::TimeSignature;
using evenflow::engine::Tick;
using evenflow::engine::ticks_per_quarter_note;
using Catch::Matchers::ContainsSubstring;
using region::Region;

namespace {

// A clip of 1000 units, looping, with no markers of its own.
Region whole_clip()
{
    return Region{.start = 0, .end = std::nullopt, .limit = 1000, .loop = true};
}

constexpr TimeSignature four_four{4, 4};
constexpr Tick beat = ticks_per_quarter_note;
constexpr Tick bar = 4 * beat;

} // namespace

TEST_CASE("The start can move anywhere before the end", "[app][AUD-40][UI-4]")
{
    const auto moved = region::set_start(whole_clip(), 250);
    REQUIRE(moved.region);
    CHECK(moved.region->start == 250);
    CHECK_FALSE(moved.region->end);
    CHECK(region::valid(*moved.region));

    // Before the beginning of the clip is the beginning.
    CHECK(region::set_start(whole_clip(), -40).region->start == 0);
}

TEST_CASE("A start at or past the end is refused, and says why", "[app][AUD-40][UI-4]")
{
    Region r = whole_clip();
    r.end = 600;
    for (const std::int64_t start : {600, 601, 5000}) {
        const auto refused = region::set_start(r, start);
        CHECK_FALSE(refused.region);
        CHECK_THAT(refused.message, ContainsSubstring("start"));
        CHECK_THAT(refused.message, ContainsSubstring("before the end"));
    }
    // With no end of its own the clip's material ends at the limit.
    CHECK_FALSE(region::set_start(whole_clip(), 1000).region);
    CHECK(region::set_start(whole_clip(), 999).region);
}

TEST_CASE("An end at or before the start is refused; one past the material is its end",
          "[app][AUD-40][UI-4]")
{
    Region r = whole_clip();
    r.start = 300;
    CHECK_FALSE(region::set_end(r, 300).region);
    CHECK_FALSE(region::set_end(r, 10).region);
    CHECK_THAT(region::set_end(r, 300).message, ContainsSubstring("after the start"));

    const auto shorter = region::set_end(r, 700);
    REQUIRE(shorter.region);
    CHECK(shorter.region->end == 700);

    // "As far as it goes" is the clip's own end, so it stays the default.
    CHECK_FALSE(region::set_end(r, 1000).region->end);
    CHECK_FALSE(region::set_end(r, 123456).region->end);
}

TEST_CASE("Moving the start keeps the loop inside the clip", "[app][AUD-41]")
{
    Region r = whole_clip();
    r.loop_start = 100;
    r.loop_length = 200;
    const auto moved = region::set_start(r, 150);
    REQUIRE(moved.region);
    // The loop cannot begin before playback does: it begins at the start, and
    // keeps its length.
    CHECK(moved.region->loop_start == 150);
    CHECK(moved.region->loop_length == 200);
    CHECK(moved.region->loop);

    // A loop that begins after the start is left alone: the clip runs into it.
    CHECK(region::set_start(r, 50).region->loop_start == 100);
}

TEST_CASE("Moving the end brings the loop in, or resets it when it is left outside",
          "[app][AUD-41]")
{
    Region r = whole_clip();
    r.loop_start = 200;
    r.loop_length = 500;

    const auto trimmed = region::set_end(r, 400);
    REQUIRE(trimmed.region);
    CHECK(trimmed.region->loop_start == 200);
    CHECK(trimmed.region->loop_length == 200); // now ends where the clip does

    const auto left_behind = region::set_end(r, 150);
    REQUIRE(left_behind.region);
    CHECK_FALSE(left_behind.region->loop_start);
    CHECK_FALSE(left_behind.region->loop_length);
    CHECK(left_behind.region->loop); // still looping, the whole clip
    CHECK(region::valid(*left_behind.region));
}

TEST_CASE("A loop starts inside the clip and is clamped to its end", "[app][AUD-41][UI-4]")
{
    Region r = whole_clip();
    r.start = 100;
    r.end = 900;

    CHECK(region::set_loop_start(r, 400).region->loop_start == 400);
    CHECK(region::set_loop_start(r, 10).region->loop_start == 100); // not before the start
    const auto late = region::set_loop_start(r, 900);
    CHECK_FALSE(late.region);
    CHECK_THAT(late.message, ContainsSubstring("loop"));

    CHECK(region::set_loop_length(r, 300).region->loop_length == 300);
    // Longer than what is left of the clip: it ends where the clip does.
    r.loop_start = 500;
    CHECK(region::set_loop_length(r, 5000).region->loop_length == 400);
    // Nothing, or less, is no loop.
    for (const std::int64_t length : {0, -5}) {
        const auto refused = region::set_loop_length(r, length);
        CHECK_FALSE(refused.region);
        CHECK_THAT(refused.message, ContainsSubstring("longer than nothing"));
    }
}

TEST_CASE("Moving the loop start keeps its length inside the clip", "[app][AUD-41]")
{
    Region r = whole_clip();
    r.loop_start = 100;
    r.loop_length = 600;
    const auto moved = region::set_loop_start(r, 700);
    REQUIRE(moved.region);
    CHECK(moved.region->loop_length == 300); // 700 + 600 would run past 1000
    CHECK(region::valid(*moved.region));
}

TEST_CASE("The whole clip is back to the start, the end and a loop over all of it",
          "[app][AUD-40][AUD-41]")
{
    Region r = whole_clip();
    r.start = 300;
    r.end = 800;
    r.loop_start = 400;
    r.loop_length = 100;
    const Region back = region::whole(r);
    CHECK(back.start == 0);
    CHECK_FALSE(back.end);
    CHECK_FALSE(back.loop_start);
    CHECK_FALSE(back.loop_length);
    CHECK(back.loop);
    CHECK(back.limit == 1000);
}

TEST_CASE("A region is valid when the engine would take it", "[app][AUD-40][AUD-41]")
{
    CHECK(region::valid(whole_clip()));
    Region r = whole_clip();
    r.start = 1000;
    CHECK_FALSE(region::valid(r));
    r = whole_clip();
    r.end = 1001;
    CHECK_FALSE(region::valid(r));
    r = whole_clip();
    r.loop_length = 0;
    CHECK_FALSE(region::valid(r));
    r = whole_clip();
    r.loop_start = 1000;
    CHECK_FALSE(region::valid(r));
    // A loop that is off may hold anything the clip had, so long as it fits.
    r = whole_clip();
    r.loop = false;
    r.loop_start = 10;
    r.loop_length = 20;
    CHECK(region::valid(r));
}

TEST_CASE("Positions read as bars and beats, counted from the clip's start", "[app][UI-4][UI-21]")
{
    CHECK(region::format_position(0, four_four) == "1.1");
    CHECK(region::format_position(2 * bar + beat, four_four) == "3.2");
    CHECK(region::format_position(bar + 20160, four_four) == "2.1.20160");
    // 3/4 has three beats to the bar, 6/8 six eighths.
    CHECK(region::format_position(3 * beat, TimeSignature{3, 4}) == "2.1");
    CHECK(region::format_position(beat, TimeSignature{6, 8}) == "1.3");
}

TEST_CASE("Positions are read back from what a musician types", "[app][UI-4][UI-21]")
{
    CHECK(region::parse_position("1.1", four_four) == 0);
    CHECK(region::parse_position("3.2", four_four) == 2 * bar + beat);
    CHECK(region::parse_position(" 3.2 ", four_four) == 2 * bar + beat);
    CHECK(region::parse_position("2.1.20160", four_four) == bar + 20160);
    CHECK(region::parse_position("3", four_four) == 2 * bar);
    // A beat past the bar's last runs into the next bar.
    CHECK(region::parse_position("1.5", four_four) == bar);
    CHECK(region::parse_position("1.3", TimeSignature{6, 8}) == beat);
    // Too many digits to be meant, or to fit.
    CHECK_FALSE(region::parse_position("999999999999999.1", four_four));
    CHECK(region::parse_position("999999999.1", TimeSignature{99, 1}));
    for (const char* bad : {"", "abc", "0.1", "1.0", "1.1.-5", "1..2", "1.1.1.1", "-1", "1.x", "2. 1"}) {
        CHECK_FALSE(region::parse_position(bad, four_four));
    }
    for (const Tick t : {Tick{0}, beat, bar + 3 * beat + 7, 100 * bar + 20160}) {
        CHECK(region::parse_position(region::format_position(t, four_four), four_four) == t);
    }
}

TEST_CASE("Lengths read as bars and beats too", "[app][UI-4][UI-21]")
{
    CHECK(region::format_length(0, four_four) == "0 beats");
    CHECK(region::format_length(bar, four_four) == "1 bar");
    CHECK(region::format_length(2 * bar, four_four) == "2 bars");
    CHECK(region::format_length(bar + 2 * beat, four_four) == "1 bar 2 beats");
    CHECK(region::format_length(beat, four_four) == "1 beat");
    CHECK(region::format_length(beat + 20160, four_four) == "1 beat 20160 ticks");
    CHECK(region::format_length(20160, four_four) == "20160 ticks");
    CHECK(region::format_length(3 * beat, TimeSignature{3, 4}) == "1 bar");
}

TEST_CASE("Lengths are read back from what is typed", "[app][UI-4][UI-21]")
{
    CHECK(region::parse_length("2 bars", four_four) == 2 * bar);
    CHECK(region::parse_length("2 bar", four_four) == 2 * bar);
    CHECK(region::parse_length("1 bar 2 beats", four_four) == bar + 2 * beat);
    CHECK(region::parse_length("2 beats 1 bar", four_four) == bar + 2 * beat);
    CHECK(region::parse_length("1.5 beats", four_four) == beat + beat / 2);
    CHECK(region::parse_length("3", four_four) == 3 * beat); // a bare number is beats
    CHECK(region::parse_length("20160 ticks", four_four) == 20160);
    CHECK(region::parse_length("1bar", four_four) == bar);
    CHECK(region::parse_length("0 beats", four_four) == 0);
    for (const char* bad : {"", "bars", "-1 bar", "1 fortnight", "1 bar 2", "x"}) {
        CHECK_FALSE(region::parse_length(bad, four_four));
    }
    for (const Tick t : {Tick{0}, beat, bar, bar + 2 * beat + 5, 7 * bar}) {
        CHECK(region::parse_length(region::format_length(t, four_four), four_four) == t);
    }
}

TEST_CASE("Positions in an unstretched clip are seconds into the file", "[app][AUD-11][UI-21]")
{
    CHECK(region::format_seconds(48000, 48000) == "1.000 s");
    CHECK(region::format_seconds(72000, 48000) == "1.500 s");
    CHECK(region::format_seconds(0, 44100) == "0.000 s");
    CHECK(region::format_seconds(3'000'000, 48000) == "1:02.500");

    CHECK(region::parse_seconds("1.25", 48000) == 60000);
    CHECK(region::parse_seconds("1.25 s", 48000) == 60000);
    CHECK(region::parse_seconds("1.25s", 48000) == 60000);
    CHECK(region::parse_seconds("250 ms", 48000) == 12000);
    CHECK(region::parse_seconds("1:02.5", 48000) == 3'000'000);
    CHECK(region::parse_seconds("2:00", 44100) == 120 * 44100);
    CHECK(region::parse_seconds("0", 48000) == 0);
    for (const char* bad : {"", "abc", "-1", "1 min", "1:2:3", "1:-5", ":5"}) {
        CHECK_FALSE(region::parse_seconds(bad, 48000));
    }
    for (const std::int64_t frames : {std::int64_t{0}, std::int64_t{48000}, std::int64_t{123 * 48}}) {
        CHECK(region::parse_seconds(region::format_seconds(frames, 48000), 48000) == frames);
    }
}

TEST_CASE("A place in the song is written and read by the bars that it has there", "[app][TMP-8]")
{
    constexpr evenflow::engine::Tick quarter = evenflow::engine::ticks_per_quarter_note;
    const evenflow::engine::TempoMap song(
        std::vector<evenflow::engine::TempoChange>{{}},
        std::vector<evenflow::engine::SignatureChange>{
            {}, {.tick = 9 * quarter, .signature = {.numerator = 3, .denominator = 4}}});
    CHECK(region::format_position(8 * quarter, song) == "3.1");
    CHECK(region::format_position(9 * quarter, song) == "4.1");
    CHECK(region::format_position(13 * quarter + 5, song) == "5.2.5");
    for (const evenflow::engine::Tick tick : {evenflow::engine::Tick{0}, 8 * quarter, 9 * quarter, 13 * quarter + 5}) {
        CHECK(region::parse_position(region::format_position(tick, song), song) == tick);
    }
    CHECK_FALSE(region::parse_position("0.1", song));
}

TEST_CASE("An edge that is dragged goes as far as it can", "[app][UI-172][AUD-40][AUD-41]")
{
    using region::Edge;
    const Region clip{.start = 100, .end = 900, .limit = 1000, .loop = true, .loop_start = 200,
                        .loop_length = 400};
    const auto at = [&](Edge edge, std::int64_t to) { return region::dragged(clip, edge, to, 50); };

    CHECK(at(Edge::start, 150).start == 150);
    CHECK(at(Edge::start, -20).start == 0);
    CHECK(at(Edge::start, 2000).start == 850);
    CHECK(at(Edge::end, 500).end == 500);
    CHECK(at(Edge::end, 0).end == 150);
    CHECK_FALSE(at(Edge::end, 5000).end.has_value()); // the material's

    // The loop's other end stays where it is.
    CHECK(at(Edge::loop_start, 300).loop_start == 300);
    CHECK(at(Edge::loop_start, 300).loop_length == 300);
    CHECK(at(Edge::loop_start, 0).loop_start == 100);
    CHECK(at(Edge::loop_start, 0).loop_length == 500);
    CHECK(at(Edge::loop_start, 800).loop_length == 50);
    CHECK(at(Edge::loop_end, 300).loop_length == 100);
    CHECK(at(Edge::loop_end, 5000).loop_length == 700);
    CHECK(at(Edge::loop_end, 0).loop_length == 50);
    CHECK(at(Edge::loop, 400).loop_start == 400);
    CHECK(at(Edge::loop, 5000).loop_start == 500);
    CHECK(at(Edge::loop, 0).loop_start == 100);
    CHECK(at(Edge::loop, 5000).loop_length == 400);

    for (const Edge edge : {Edge::start, Edge::end, Edge::loop_start, Edge::loop_end, Edge::loop}) {
        for (std::int64_t to = -100; to <= 1100; to += 37) {
            CHECK(region::valid(at(edge, to)));
        }
    }
    // With less than that much of it there, nothing moves.
    const Region narrow{.start = 10, .end = 20, .limit = 1000};
    CHECK(region::dragged(narrow, Edge::start, 0, 50).start == 10);
    CHECK(region::dragged(narrow, Edge::end, 500, 50).end == 500);
}
