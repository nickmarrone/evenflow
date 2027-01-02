// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/note_tools.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <random>
#include <stdexcept>
#include <vector>

using namespace evenflow::engine;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick sixteenth = quarter / 4;
constexpr Tick bar = 4 * quarter;

using Notes = std::vector<MidiNote>;

MidiNote note(Tick start, Tick length = sixteenth, std::uint8_t pitch = 60,
              std::uint8_t velocity = 100)
{
    return {.pitch = pitch, .start = start, .length = length, .velocity = velocity};
}

std::vector<std::size_t> all_of(const Notes& notes)
{
    std::vector<std::size_t> all(notes.size());
    std::iota(all.begin(), all.end(), 0U);
    return all;
}

// Some that lie anywhere, with several at each pitch.
Notes loose_notes(std::uint32_t seed)
{
    std::mt19937 random(seed);
    Notes notes;
    for (int n = 0; n < 60; ++n) {
        notes.push_back(note(static_cast<Tick>(random() % static_cast<unsigned>(bar)),
                             1 + static_cast<Tick>(random() % static_cast<unsigned>(quarter)),
                             static_cast<std::uint8_t>(60 + random() % 4),
                             static_cast<std::uint8_t>(1 + random() % 127)));
    }
    normalize_notes(notes);
    return notes;
}

} // namespace

TEST_CASE("Notes are quantized to the tick, by strength and with swing", "[engine][NOTE-1]")
{
    const Notes notes{note(100), note(sixteenth - 1000, sixteenth, 62),
                      note(2 * sixteenth + 400, 3 * sixteenth, 64)};
    const auto all = all_of(notes);

    const auto whole = quantize_notes(notes, all, {.step = sixteenth}, bar);
    CHECK(whole.notes
          == Notes{note(0), note(sixteenth, sixteenth, 62),
                   note(2 * sixteenth, 3 * sixteenth, 64)});
    CHECK(whole.chosen == whole.notes);

    const auto half = quantize_notes(notes, all, {.step = sixteenth, .strength = 0.5}, bar);
    CHECK(half.notes
          == Notes{note(50), note(sixteenth - 500, sixteenth, 62),
                   note(2 * sixteenth + 200, 3 * sixteenth, 64)});
    CHECK(quantize_notes(notes, all, {.step = sixteenth, .strength = 0.0}, bar).notes == notes);

    // Every second step is later: at 66 % two thirds of the way.
    const auto swung = quantize_notes(notes, all, {.step = sixteenth, .swing = 0.75}, bar);
    CHECK(swung.notes
          == Notes{note(0), note(sixteenth * 3 / 2, sixteenth, 62),
                   note(2 * sixteenth, 3 * sixteenth, 64)});
    CHECK(nearest_step(sixteenth, {.step = sixteenth, .swing = 0.55})
          == 2 * sixteenth * 55 / 100);

    // Triplets.
    const Tick triplet = quarter / 3;
    CHECK(quantize_notes(Notes{note(triplet + 700)}, std::vector<std::size_t>{0},
                         {.step = triplet}, bar)
              .notes
          == Notes{note(triplet)});

    // What is near is left as it is.
    const auto near = quantize_notes(notes, all, {.step = sixteenth, .leave = 0.03}, bar);
    CHECK(near.notes
          == Notes{note(100), note(sixteenth, sixteenth, 62),
                   note(2 * sixteenth + 400, 3 * sixteenth, 64)});
}

TEST_CASE("Ends are quantized too, and no note ends where it starts", "[engine][NOTE-1]")
{
    const Notes notes{note(100, sixteenth + 300), note(quarter, 3000, 62)};
    const auto all = all_of(notes);
    CHECK(quantize_notes(notes, all, {.step = sixteenth, .starts = false, .ends = true}, bar).notes
          == Notes{note(100, sixteenth - 100), note(quarter, sixteenth, 62)});
    CHECK(quantize_notes(notes, all, {.step = sixteenth, .ends = true}, bar).notes
          == Notes{note(0, sixteenth), note(quarter, sixteenth, 62)});
    // Moved by none of the way, what is short already is as it was.
    const Notes tiny{note(quarter, 100)};
    CHECK(quantize_notes(tiny, all_of(tiny), {.step = sixteenth, .ends = true, .strength = 0.0}, bar)
              .notes
          == tiny);
    // A note that is shorter than the grid lasts until the next step, not nothing.
    const std::vector<MidiNote> shorter{{.pitch = 60, .start = 100, .length = sixteenth}};
    const auto to_eighths = quantize_notes(shorter, all_of(shorter),
                                           {.step = 2 * sixteenth, .ends = true}, bar)
                                .notes;
    CHECK(to_eighths[0].start == 0);
    CHECK(to_eighths[0].length == 2 * sixteenth);
    // None goes to the end of the clip, where it would not be heard.
    const Notes late{note(bar - 200, 200)};
    CHECK(quantize_notes(late, all_of(late), {.step = quarter}, bar).notes
          == Notes{note(bar - quarter, 200)});
    CHECK_THROWS_AS(quantize_notes(notes, all, {.step = 0}, bar), std::invalid_argument);
    CHECK_THROWS_AS(quantize_notes(notes, all, {.swing = 0.8}, bar), std::invalid_argument);
    CHECK_THROWS_AS(quantize_notes(notes, std::vector<std::size_t>{2}, {}, bar),
                    std::out_of_range);
}

TEST_CASE("The tools keep the notes of a pitch apart, and lose none", "[engine][NOTE-1][NOTE-2]")
{
    // The nearer one goes to the step, the other stays.
    const Notes pair{note(200, 300), note(900, 500)};
    CHECK(quantize_notes(pair, all_of(pair), {.step = sixteenth}, bar).notes
          == Notes{note(0, 300), note(900, 500)});
    // One that is not chosen stays, whatever comes.
    const Notes held{note(0, 900), note(1000, 900)};
    const auto beside = quantize_notes(held, std::vector<std::size_t>{1}, {.step = sixteenth}, bar);
    CHECK(beside.notes == held);
    CHECK(beside.chosen == Notes{held[1]});

    for (std::uint32_t seed = 1; seed <= 200; ++seed) {
        const Notes notes = loose_notes(seed);
        std::vector<std::size_t> some;
        for (std::size_t n = seed % 3; n < notes.size(); n += 1 + seed % 3) {
            some.push_back(n);
        }
        const std::vector<ChangedNotes> made{
            quantize_notes(notes, some, {.step = quarter, .swing = 0.6}, bar),
            quantize_notes(notes, some, {.step = sixteenth, .ends = true, .strength = 0.7}, bar),
            humanize_notes(notes, some, {.starts = 4000, .velocities = 30}, bar, seed)};
        for (const ChangedNotes& each : made) {
            CHECK(valid_notes(each.notes));
            CHECK(each.notes.size() == notes.size());
            CHECK(each.chosen.size() == some.size());
        }
    }
}

TEST_CASE("Humanized, notes and velocities go evenly to both sides, and not too far",
          "[engine][NOTE-2]")
{
    Notes notes;
    for (int n = 0; n < 4000; ++n) {
        notes.push_back(note((n + 1) * sixteenth, 1000, 60, 64));
    }
    const Tick length = 4002 * sixteenth;
    const HumanizeNotes how{.starts = 3000, .velocities = 20};
    const auto made = humanize_notes(notes, all_of(notes), how, length, 7);
    REQUIRE(made.notes.size() == notes.size());
    double way = 0.0;
    double harder = 0.0;
    Tick farthest = 0;
    int most = 0;
    for (std::size_t n = 0; n < notes.size(); ++n) {
        const Tick by = made.notes[n].start - notes[n].start;
        const int change = made.notes[n].velocity - notes[n].velocity;
        way += static_cast<double>(by);
        harder += change;
        farthest = std::max(farthest, std::abs(by));
        most = std::max(most, std::abs(change));
        CHECK(made.notes[n].length == 1000);
    }
    CHECK(farthest <= 3000);
    CHECK(farthest > 2900);
    CHECK(most == 20);
    CHECK(std::abs(way / 4000.0) < 150.0);
    CHECK(std::abs(harder / 4000.0) < 1.0);
    CHECK(humanize_notes(notes, all_of(notes), how, length, 7) == made);
    CHECK_FALSE(humanize_notes(notes, all_of(notes), how, length, 8) == made);
    // It stays in the clip, and in what a velocity can be.
    const Notes edge{note(0, 1000, 60, 1), note(bar - 1, 1000, 62, 127)};
    for (std::uint64_t seed = 0; seed < 50; ++seed) {
        const auto there = humanize_notes(edge, all_of(edge), how, bar, seed);
        CHECK(valid_notes(there.notes));
        CHECK(there.notes.back().start < bar);
    }
}

TEST_CASE("Notes are split at a place or into equal parts, and joined again", "[engine][NOTE-4]")
{
    const Notes notes{note(0, quarter), note(sixteenth, sixteenth, 64, 80)};
    const auto cut = split_notes_at(notes, all_of(notes), 1000);
    CHECK(cut.notes
          == Notes{note(0, 1000), note(1000, quarter - 1000), note(sixteenth, sixteenth, 64, 80)});
    CHECK(split_notes_at(notes, std::vector<std::size_t>{1}, 1000).notes == notes);
    CHECK(split_notes_at(notes, all_of(notes), sixteenth).notes.size() == 3); // not at an edge
    CHECK(join_notes(cut.notes, all_of(cut.notes), false).notes == notes);

    const auto parts = split_notes_into(notes, std::vector<std::size_t>{1}, 7);
    REQUIRE(parts.notes.size() == 8);
    CHECK(parts.chosen.size() == 7);
    CHECK(valid_notes(parts.notes));
    for (const MidiNote& part : parts.chosen) {
        CHECK(part.velocity == 80);
        CHECK(std::abs(part.length * 7 - sixteenth) < 7);
    }
    CHECK(join_notes(parts.notes, all_of(parts.notes), false).notes == notes);
    const Notes tiny{note(0, 5)};
    CHECK(split_notes_into(tiny, all_of(tiny), 16).notes == tiny);
}

TEST_CASE("Joined notes have the velocity of the first, and go over gaps only if told",
          "[engine][NOTE-4]")
{
    const Notes notes{note(0, 1000, 60, 50), note(500, 200, 61), note(1000, 1000, 60, 90),
                      note(5000, 1000, 60, 10)};
    CHECK(join_notes(notes, all_of(notes), false).notes
          == Notes{note(0, 2000, 60, 50), note(500, 200, 61), note(5000, 1000, 60, 10)});
    const auto over = join_notes(notes, all_of(notes), true);
    CHECK(over.notes == Notes{note(0, 6000, 60, 50), note(500, 200, 61)});
    CHECK(over.chosen == over.notes);
    // Not over one between them that is not chosen.
    CHECK(join_notes(notes, std::vector<std::size_t>{0, 3}, true).notes == notes);
}

TEST_CASE("Notes are switched off and stay in the clip", "[engine][NOTE-3]")
{
    const Notes notes{note(0), note(quarter)};
    const auto off = switch_notes(notes, std::vector<std::size_t>{1}, true);
    REQUIRE(off.notes.size() == 2);
    CHECK_FALSE(off.notes[0].off);
    CHECK(off.notes[1].off);
    CHECK(valid_notes(off.notes));
    CHECK(switch_notes(off.notes, std::vector<std::size_t>{1}, false).notes == notes);
}

TEST_CASE("Notes are put behind others with all they have, and never behind the clip's end",
          "[engine][NOTE-12]")
{
    MidiNote odd = note(quarter, quarter, 64, 90);
    odd.chance = 40;
    odd.velocity_spread = 12;
    odd.repeats = 3;
    odd.off = true;
    const Notes others{note(quarter + sixteenth, sixteenth, 60), odd};

    // The first of them in time is at the place, whichever it is in the list.
    const auto put = put_notes(Notes{note(0)}, others, 2 * quarter, bar);
    REQUIRE(put.notes.size() == 3);
    odd.start = 2 * quarter;
    CHECK(put.notes[0] == note(0));
    CHECK(put.notes[1] == odd);
    CHECK(put.notes[2] == note(2 * quarter + sixteenth, sixteenth, 60));
    CHECK(put.chosen.size() == 2);

    // One goes over the end and is shortened, the other would start behind it.
    const auto late = put_notes({}, others, bar - sixteenth, bar);
    odd.start = bar - sixteenth;
    odd.length = sixteenth;
    CHECK(late.notes == Notes{odd});
    CHECK(late.chosen == Notes{odd});
    CHECK(put_notes({}, others, bar, bar).chosen.empty());
    CHECK(put_notes(others, {}, 0, bar).notes == others);
}

TEST_CASE("Notes that are put cut those of their pitch as a moved note does", "[engine][NOTE-12]")
{
    const Notes there{note(0, 2 * quarter), note(0, 2 * quarter, 72), note(2 * quarter)};
    const auto put = put_notes(there, Notes{note(0, 2 * quarter)}, quarter, bar);
    CHECK(put.notes
          == Notes{note(0, quarter), note(0, 2 * quarter, 72), note(quarter, 2 * quarter)});
    CHECK(valid_notes(put.notes));
}

TEST_CASE("The groups of notes that are put are others than those that are there",
          "[engine][NOTE-12][NOTE-7]")
{
    const auto of = [](Tick start, std::uint16_t group) {
        MidiNote made = note(start);
        made.group = group;
        return made;
    };
    const Notes there{of(0, 1), of(sixteenth, 1), of(2 * sixteenth, 3)};
    const auto put = put_notes(there, Notes{of(0, 1), of(sixteenth, 1), of(2 * sixteenth, 3),
                                            of(3 * sixteenth, 0)},
                               quarter, bar);
    REQUIRE(put.chosen.size() == 4);
    CHECK(put.chosen[0].group == 2);
    CHECK(put.chosen[1].group == 2);
    CHECK(put.chosen[2].group == 4);
    CHECK(put.chosen[3].group == 0);
}
