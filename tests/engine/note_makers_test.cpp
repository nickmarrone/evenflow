// SPDX-License-Identifier: AGPL-3.0-or-later

// Rhythms, lines and chords as ordinary notes (NOTE-10).

#include <evenflow/engine/note_makers.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;

namespace {

constexpr Tick sixteenth = ticks_per_quarter_note / 4;
constexpr Tick bar = 16 * sixteenth;

std::string rhythm(int hits, int steps, int offset = 0)
{
    std::string marks(static_cast<std::size_t>(steps), '.');
    for (const MidiNote& note :
         make_rhythm({.hits = hits, .steps = steps, .offset = offset}, 0, steps * sixteenth)) {
        marks[static_cast<std::size_t>(note.start / sixteenth)] = 'x';
    }
    return marks;
}

void check_within(const std::vector<MidiNote>& notes, Tick from, Tick to)
{
    CHECK(valid_notes(notes));
    CHECK(std::ranges::all_of(
        notes, [&](const MidiNote& note) { return note.start >= from && note.end() <= to; }));
}

} // namespace

TEST_CASE("A rhythm spreads its hits as evenly as it goes, turned by an offset",
          "[engine][NOTE-10]")
{
    CHECK(rhythm(4, 16) == "x...x...x...x...");
    CHECK(rhythm(3, 8) == "x..x..x.");
    CHECK(rhythm(3, 8, 1) == ".x..x..x");
    CHECK(rhythm(3, 8, -1) == "..x..x.x");
    CHECK(rhythm(3, 8, 9) == rhythm(3, 8, 1));
    CHECK(rhythm(0, 5) == ".....");
    CHECK(rhythm(5, 5) == "xxxxx");
    for (int steps = 1; steps <= MakeRhythm::most_steps; ++steps) {
        for (int hits = 1; hits <= steps; ++hits) {
            const auto notes =
                make_rhythm({.hits = hits, .steps = steps}, 0, 2 * steps * sixteenth);
            REQUIRE(notes.size() == static_cast<std::size_t>(2 * hits));
            std::set<Tick> gaps;
            for (std::size_t n = 1; n < notes.size(); ++n) {
                gaps.insert((notes[n].start - notes[n - 1].start) / sixteenth);
            }
            CHECK(*gaps.rbegin() - *gaps.begin() <= 1);
        }
    }
    CHECK_THROWS_AS(make_rhythm({.hits = 9, .steps = 8}, 0, bar), std::invalid_argument);
    CHECK_THROWS_AS(make_rhythm({}, bar, bar), std::invalid_argument);
}

TEST_CASE("What is made lies in the time and in the scale", "[engine][NOTE-10][acceptance]")
{
    for (const NamedScale& named : named_scales()) {
        for (std::uint8_t root = 0; root < 12; ++root) {
            const Scale scale{.root = root, .steps = named.steps};
            const Tick from = 3 * sixteenth;
            const Tick to = bar + 100; // not on the grid
            const auto line =
                make_line({.low = 50, .high = 70, .leap = 3, .rests = 10}, scale, from, to, root);
            check_within(line, from, to);
            CHECK(std::ranges::all_of(line, [&](const MidiNote& note) {
                return scale.has(note.pitch) && note.pitch >= 50 && note.pitch <= 70;
            }));
            const auto chords = make_chords({.step = 4 * sixteenth}, scale, from, to);
            check_within(chords, from, to);
            CHECK(chords.size() == 12);
            CHECK(std::ranges::all_of(
                chords, [&](const MidiNote& note) { return scale.has(note.pitch); }));
        }
    }
}

TEST_CASE("A line leaps no farther than it may, and rests as often as is set", "[engine][NOTE-10]")
{
    const MakeLine how{.low = 0, .high = 127, .leap = 2, .rests = 0};
    const auto line = make_line(how, Scale{}, 0, 400 * sixteenth, 5);
    REQUIRE(line.size() == 400);
    for (std::size_t n = 1; n < line.size(); ++n) {
        CHECK(std::abs(line[n].pitch - line[n - 1].pitch) <= 2);
    }
    CHECK(make_line(how, Scale{}, 0, 400 * sixteenth, 5) == line);
    CHECK(make_line(how, Scale{}, 0, 400 * sixteenth, 6) != line);
    CHECK(make_line({.rests = 100}, Scale{}, 0, bar, 1).empty());
    CHECK_THROWS_AS(make_line({.low = 61, .high = 61}, Scale{.root = 0, .steps = 1}, 0, bar, 1),
                    std::invalid_argument);
}

TEST_CASE("Chords stand on the steps of the scale", "[engine][NOTE-10]")
{
    const Scale major{.root = 9, .steps = named_scales().front().steps}; // A
    const auto notes = make_chords({.on = {1, 4}, .voices = 4}, major, 0, 2 * bar);
    std::vector<int> pitches;
    for (const MidiNote& note : notes) {
        pitches.push_back(note.pitch);
    }
    CHECK(pitches == std::vector{57, 61, 64, 68, 62, 66, 69, 73});
    CHECK(notes.back().start == bar);
    CHECK_THROWS_AS(make_chords({.low = 120}, major, 0, bar), std::out_of_range);
    CHECK_THROWS_AS(make_chords({.on = {}}, major, 0, bar), std::invalid_argument);

    const std::vector<MidiNote> there{{.pitch = 57, .start = 0, .length = 2 * bar},
                                      {.pitch = 90, .start = 0}};
    const auto all = with_made(there, notes);
    CHECK(valid_notes(all.notes));
    CHECK(all.chosen == notes);
    CHECK(all.notes.size() == 9); // one began where a made one does
}
