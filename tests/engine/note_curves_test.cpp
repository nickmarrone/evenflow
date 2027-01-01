// SPDX-License-Identifier: AGPL-3.0-or-later

// The curves of single notes, which are a part of them (MPE-2, MPE-3).

#include "wav_writer.hpp"

#include <evenflow/engine/midi_clip_transforms.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/note_curves.hpp>
#include <evenflow/engine/note_tools.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

using namespace evenflow::engine;
using Catch::Approx;
using evenflow::test::TempFolder;
using Kind = NoteExpressionKind;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;

// It bends up by two semitones over its length, and is pressed from its middle on.
MidiNote bending(std::uint8_t pitch = 60, Tick start = 0, Tick length = quarter)
{
    return {.pitch = pitch,
            .start = start,
            .length = length,
            .release = 30,
            .curves = NoteCurves()
                          .with(Kind::bend, {{.tick = 0, .value = 0.0},
                                             {.tick = length, .value = 2.0}})
                          .with(Kind::pressure, {{.tick = 0, .value = 0.0, .hold = true},
                                                 {.tick = length / 2, .value = 0.75}})};
}

double bend_at(const MidiNote& note, Tick tick)
{
    return note.curves.value_at(Kind::bend, tick);
}

} // namespace

TEST_CASE("The curves of a note say what it has at each of its ticks", "[engine][MPE-2]")
{
    const NoteCurves none;
    CHECK(none.none());
    CHECK(none.steps().empty());
    CHECK(none.value_at(Kind::bend, 0) == 0.0);
    CHECK(none.value_at(Kind::slide, 0) == 0.5);

    const MidiNote note = bending();
    // Within a cent, on a slope too.
    for (Tick tick = 0; tick <= quarter; tick += 77) {
        CHECK(std::abs(bend_at(note, tick) - 2.0 * static_cast<double>(tick) / quarter) < 0.01);
    }
    CHECK(note.curves.value_at(Kind::pressure, quarter / 2 - 1) == 0.0);
    CHECK(note.curves.value_at(Kind::pressure, quarter / 2) == 0.75);
    CHECK(note.curves.value_at(Kind::pressure, 9 * quarter) == 0.75);
    CHECK(std::ranges::is_sorted(note.curves.steps(), {}, &NoteCurves::Step::tick));
    CHECK(note == bending());
    CHECK(note.curves.with(Kind::bend, {}) != note.curves);
    CHECK(note.curves.with(Kind::bend, {}).with(Kind::pressure, {}).none());

    CHECK_FALSE(points_refusal(Kind::bend, {{.tick = 0, .value = -96.0}}));
    CHECK(points_refusal(Kind::bend, {{.tick = 0, .value = 96.1}}));
    CHECK(points_refusal(Kind::slide, {{.tick = 0, .value = -0.1}}));
    CHECK(points_refusal(Kind::slide, {{.tick = 5, .value = 0.1}, {.tick = 4, .value = 0.1}}));
}

TEST_CASE("The curves are moved, cut, joined, turned and stretched with their note",
          "[engine][MPE-3]")
{
    const std::vector<MidiNote> notes{bending()};
    const std::vector<std::size_t> first{0};

    const auto halves = split_notes_at(notes, first, quarter / 2).notes;
    REQUIRE(halves.size() == 2);
    CHECK(bend_at(halves[0], quarter / 4) == Approx(0.5).margin(0.01));
    CHECK(bend_at(halves[1], 0) == Approx(1.0).margin(0.01));
    CHECK(bend_at(halves[1], quarter / 2) == Approx(2.0).margin(0.01));
    CHECK(halves[1].curves.value_at(Kind::pressure, 0) == 0.75);

    const auto whole = join_notes(halves, std::vector<std::size_t>{0, 1}, false).notes;
    REQUIRE(whole.size() == 1);
    for (Tick tick = 0; tick < quarter; tick += 500) {
        CHECK(bend_at(whole[0], tick) == Approx(bend_at(notes[0], tick)).margin(0.011));
        CHECK(whole[0].curves.value_at(Kind::pressure, tick)
              == notes[0].curves.value_at(Kind::pressure, tick));
    }

    const auto thirds = split_notes_into(notes, first, 3).notes;
    REQUIRE(thirds.size() == 3);
    CHECK(bend_at(thirds[2], 0) == Approx(4.0 / 3.0).margin(0.01));

    const auto turned = reverse_notes(notes, first, 0, 2 * quarter).notes;
    CHECK(turned[0].start == quarter);
    CHECK(bend_at(turned[0], 0) == Approx(2.0).margin(0.01));
    CHECK(bend_at(turned[0], quarter) == Approx(0.0).margin(0.01));
    CHECK(turned[0].curves.value_at(Kind::pressure, quarter / 4) == 0.75);
    CHECK(turned[0].curves.value_at(Kind::pressure, 3 * quarter / 4) == 0.0);

    const auto slower = stretch_notes(notes, first, 0, 2, 1).notes;
    CHECK(bend_at(slower[0], quarter) == Approx(1.0).margin(0.01));

    // Its start is pulled to the right, and back to the left.
    MidiNote note = bending(60, quarter);
    note.cut_front(quarter / 4);
    CHECK(note.start == quarter + quarter / 4);
    CHECK(note.end() == 2 * quarter);
    CHECK(bend_at(note, 0) == Approx(0.5).margin(0.01));
    note.cut_front(-quarter / 2);
    CHECK(bend_at(note, 0) == Approx(0.5).margin(0.01));
    CHECK(bend_at(note, 3 * quarter / 4) == Approx(1.0).margin(0.01));
}

TEST_CASE("What was played is thinned to a cent, and a step of 128", "[engine][MPE-3]")
{
    AutomationPoints bend;
    AutomationPoints slide;
    for (Tick tick = 0; tick < 4 * quarter; tick += 640) {
        const double way = static_cast<double>(tick) / quarter;
        bend.push_back({.tick = tick, .value = 0.4 * std::sin(6.0 * way)});
        slide.push_back({.tick = tick, .value = 0.5 + 0.4 * std::sin(2.0 * way)});
    }
    const NoteCurves played = NoteCurves().with(Kind::bend, bend).with(Kind::slide, slide);
    const NoteCurves thin = played.thinned();
    CHECK(thin.points(Kind::bend).size() < bend.size() / 3);
    CHECK(thin.points(Kind::slide).size() < slide.size() / 3);
    double off = 0.0;
    double slid = 0.0;
    for (Tick tick = 0; tick < 4 * quarter; tick += 640) {
        off = std::max(off, std::abs(thin.value_at(Kind::bend, tick)
                                     - played.value_at(Kind::bend, tick)));
        slid = std::max(slid, std::abs(thin.value_at(Kind::slide, tick)
                                       - played.value_at(Kind::slide, tick)));
    }
    // And what a step on the slope is off.
    CHECK(off <= 0.0155);
    CHECK(slid <= 1.0 / 127.0 + 0.002);
}

TEST_CASE("A note's curves and its release are saved and opened", "[engine][MPE-3][PRJ-54]")
{
    TempFolder folder;
    Project project{folder.path()};
    const TrackId track = project.add_midi_track("Keys");
    const ClipId clip = project.create_midi_clip(track, 0).id;
    project.add_midi_note(clip, bending(60, 100));
    project.add_midi_note(clip, {.pitch = 64, .start = 200, .length = 300, .velocity = 9});
    const std::string text = project_document(project);
    const Project opened = read_project_document(text, folder.path());
    CHECK(opened.track(track).slots[0].clip.midi()->notes == project.track(track).slots[0].clip.midi()->notes);
    CHECK(opened.track(track).slots[0].clip.midi()->notes.front().release == 30);
    CHECK(opened.track(track).slots[0].clip.midi()->notes.back().curves.none());
    // One bends no further than there is.
    std::string wrong = text;
    const std::size_t at = wrong.find("\"value\": 2");
    REQUIRE(at != std::string::npos);
    wrong.replace(at, 10, "\"value\": 200");
    CHECK_THROWS(read_project_document(wrong, folder.path()));
}
