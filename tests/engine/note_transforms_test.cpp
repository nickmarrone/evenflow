// SPDX-License-Identifier: AGPL-3.0-or-later

// The scales, and what turns, moves and stretches the notes of a clip (NOTE-5, NOTE-9).

#include "wav_writer.hpp"

#include <evenflow/engine/controller_curve.hpp>
#include <evenflow/engine/midi_clip_transforms.hpp>
#include <evenflow/engine/note_tools.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/scales.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;

using Notes = std::vector<MidiNote>;

MidiNote note(int pitch, Tick start, Tick length = quarter, int velocity = 100)
{
    return {.pitch = static_cast<std::uint8_t>(pitch), .start = start, .length = length,
            .velocity = static_cast<std::uint8_t>(velocity)};
}

std::vector<std::size_t> all_of(const Notes& notes)
{
    std::vector<std::size_t> all(notes.size());
    std::iota(all.begin(), all.end(), 0U);
    return all;
}

Notes some_notes(std::uint32_t seed, Tick length)
{
    std::mt19937 random(seed);
    Notes notes;
    for (int n = 0; n < 50; ++n) {
        const auto start = static_cast<Tick>(random() % static_cast<unsigned>(length));
        const auto lasts = 1 + static_cast<Tick>(random() % static_cast<unsigned>(quarter));
        notes.push_back(note(static_cast<int>(40 + random() % 30), start,
                             std::min(lasts, length - start), static_cast<int>(1 + random() % 127)));
    }
    normalize_notes(notes);
    return notes;
}

const Scale c_major{.root = 0, .steps = named_scales().front().steps};

} // namespace

TEST_CASE("There are at least 15 scales, each with its root and a name", "[engine][NOTE-9]")
{
    CHECK(named_scales().size() >= 15);
    std::set<std::string_view> names;
    std::set<std::uint16_t> steps;
    for (const NamedScale& named : named_scales()) {
        const Scale scale{.root = 2, .steps = named.steps};
        CHECK(scale.valid());
        CHECK(scale.has(2));
        CHECK(scale.has(62));
        names.insert(named.name);
        steps.insert(named.steps);
    }
    CHECK(names.size() == named_scales().size());
    CHECK(steps.size() == named_scales().size());
    CHECK(scale_name({.root = 2, .steps = c_major.steps}) == "D Major");
    CHECK(scale_name({.root = 1, .steps = 0b10000001}) == "C# and 1 other");
    CHECK_FALSE(Scale{.root = 12}.valid());
    CHECK_FALSE(Scale{.steps = 0}.valid());
}

TEST_CASE("Fitted to a scale no note is beside it, and goes down where two are as near",
          "[engine][NOTE-9]")
{
    CHECK(nearest_in(c_major, 61) == 60); // C# lies between C and D
    CHECK(nearest_in(c_major, 66) == 65);
    CHECK(nearest_in(c_major, 64) == 64);
    CHECK(nearest_in({.root = 0, .steps = 1}, 127) == 120);
    CHECK(nearest_in({.root = 11, .steps = 1}, 0) == 11);
    for (std::uint32_t seed = 0; seed < 40; ++seed) {
        const Notes notes = some_notes(seed, bar);
        for (const NamedScale& named : named_scales()) {
            const Scale scale{.root = static_cast<std::uint8_t>(seed % 12), .steps = named.steps};
            const auto fitted = fit_notes(scale, notes, all_of(notes));
            CHECK(valid_notes(fitted.notes));
            CHECK(std::ranges::all_of(fitted.notes,
                                      [&](const MidiNote& each) { return scale.has(each.pitch); }));
        }
    }
}

TEST_CASE("Notes are transposed by semitones or by steps of the scale", "[engine][NOTE-5]")
{
    const Notes notes{note(60, 0), note(61, quarter), note(71, 2 * quarter)};
    CHECK(transpose_notes(notes, all_of(notes), 12).notes
          == Notes{note(72, 0), note(73, quarter), note(83, 2 * quarter)});
    CHECK(transpose_notes_in(c_major, notes, all_of(notes), 2).notes
          == Notes{note(64, 0), note(65, quarter), note(74, 2 * quarter)});
    CHECK(transpose_notes_in(c_major, notes, all_of(notes), -7).notes
          == transpose_notes(notes, all_of(notes), -12).notes);
    CHECK_THROWS_AS(transpose_notes(notes, all_of(notes), 60), std::out_of_range);
    CHECK_THROWS_AS(transpose_notes_in(c_major, notes, all_of(notes), -40), std::out_of_range);
    // It cuts one that is not chosen, as a drag does.
    const auto over = transpose_notes(notes, std::vector<std::size_t>{0}, 1);
    CHECK(over.notes == Notes{note(61, 0), note(61, quarter), note(71, 2 * quarter)});
    CHECK(over.chosen == Notes{note(61, 0)});
}

TEST_CASE("Turned upside down or reversed twice, the notes are as they were", "[engine][NOTE-5]")
{
    const Notes chord{note(60, 0), note(64, 0), note(67, quarter)};
    CHECK(invert_notes(chord, all_of(chord), 60, 60).notes
          == Notes{note(56, 0), note(60, 0), note(53, quarter)});
    CHECK_THROWS_AS(invert_notes(chord, all_of(chord), 0, 10), std::out_of_range);
    CHECK(reverse_notes(chord, all_of(chord), 0, bar).notes
          == Notes{note(67, 2 * quarter), note(60, 3 * quarter), note(64, 3 * quarter)});
    for (std::uint32_t seed = 0; seed < 100; ++seed) {
        const Notes notes = some_notes(seed, bar);
        const auto down = invert_notes(notes, all_of(notes), 40, 69);
        CHECK(valid_notes(down.notes));
        CHECK(invert_notes(down.notes, all_of(down.notes), 40, 69).notes == notes);
        const auto back = reverse_notes(notes, all_of(notes), 0, bar);
        CHECK(valid_notes(back.notes));
        CHECK(reverse_notes(back.notes, all_of(back.notes), 0, bar).notes == notes);
        const auto twice = stretch_notes(notes, all_of(notes), 0, 2, 1);
        CHECK(stretch_notes(twice.notes, all_of(twice.notes), 0, 1, 2).notes == notes);
    }
}

TEST_CASE("Notes are made legato, or all of a length", "[engine][NOTE-5]")
{
    const Notes notes{note(60, 0, 100), note(64, 0, 200), note(62, quarter, 3 * quarter),
                      note(65, 2 * quarter, 50)};
    CHECK(make_legato(notes, all_of(notes)).notes
          == Notes{note(60, 0), note(64, 0), note(62, quarter), note(65, 2 * quarter, 50)});
    CHECK(set_lengths(notes, all_of(notes), 700).notes
          == Notes{note(60, 0, 700), note(64, 0, 700), note(62, quarter, 700),
                   note(65, 2 * quarter, 700)});
    // Not into the next of its pitch.
    const Notes close{note(60, 0, 100), note(60, 500, 100)};
    CHECK(set_lengths(close, all_of(close), 700).notes
          == Notes{note(60, 0, 500), note(60, 500, 700)});
}

TEST_CASE("Velocities are raised, scaled, and drawn from one to another", "[engine][NOTE-5]")
{
    const Notes notes{note(60, 0, 10, 20), note(61, quarter, 10, 60),
                      note(62, 2 * quarter, 10, 120)};
    const auto velocities = [](const ChangedNotes& changed) {
        std::vector<int> all;
        for (const MidiNote& each : changed.notes) {
            all.push_back(each.velocity);
        }
        return all;
    };
    CHECK(velocities(change_velocities(notes, all_of(notes), 100, 10)) == std::vector{30, 70, 127});
    CHECK(velocities(change_velocities(notes, all_of(notes), 50, 0)) == std::vector{10, 30, 60});
    CHECK(velocities(change_velocities(notes, all_of(notes), 0, 0)) == std::vector{1, 1, 1});
    CHECK(velocities(draw_velocities(notes, all_of(notes), 10, 110)) == std::vector{10, 60, 110});
    CHECK(velocities(draw_velocities(notes, std::vector<std::size_t>{1}, 10, 110))
          == std::vector{20, 10, 120});
}

TEST_CASE("A clip turned round has its controllers backwards too, and twice is as it was",
          "[engine][NOTE-5][MID-43]")
{
    MidiClip clip;
    clip.length = bar;
    clip.notes = some_notes(3, bar);
    clip.start = quarter;
    clip.end = 3 * quarter;
    clip.loop_length = quarter;
    const MidiController wheel{.kind = MidiController::Kind::control_change, .number = 1};
    clip.controllers.emplace_back(
        wheel, AutomationPoints{{.tick = 0, .value = 10, .hold = true},
                                {.tick = quarter, .value = 40, .curve = 0.6},
                                {.tick = 2 * quarter, .value = 120},
                                {.tick = 2 * quarter, .value = 5},
                                {.tick = 3 * quarter, .value = 90}});
    const MidiClip turned = reversed_clip(clip);
    CHECK(turned.start == quarter);
    CHECK(turned.region_end() == 3 * quarter);
    CHECK(turned.loop_begin() == 2 * quarter);
    CHECK(turned.loop_end() == 3 * quarter);
    const ControllerCurve& before = clip.controllers.front();
    const ControllerCurve& after = turned.controllers.front();
    int farthest = 0;
    for (Tick tick = 50; tick < bar; tick += 997) {
        if (tick % quarter > 200 && tick % quarter < quarter - 200) { // beside the jumps
            farthest = std::max(farthest,
                                std::abs(before.value_at(tick) - after.value_at(bar - tick)));
        }
    }
    CHECK(farthest <= 1);
    CHECK(reversed_clip(turned) == clip);

    const MidiClip twice = stretched_clip(clip, 2, 1);
    CHECK(twice.length == 2 * bar);
    CHECK(twice.loop_end() == 4 * quarter);
    CHECK(twice.controllers.front().value_at(bar + 5) == 5);
    CHECK(stretched_clip(twice, 1, 2) == clip);
}

TEST_CASE("A new clip takes over the Project's scale, and both are kept in the document",
          "[engine][NOTE-9][PRJ-2]")
{
    TempFolder folder;
    Project project{folder.path()};
    const TrackId track = project.add_midi_track("Keys");
    (void)project.create_midi_clip(track, 0);
    const auto scale_at = [](const Project& in, std::size_t scene) {
        return in.tracks().front().slots.at(scene).clip.midi()->scale;
    };
    CHECK_FALSE(project.scale());
    const Scale dorian{.root = 2, .steps = named_scales()[4].steps};
    const auto shot = project.snapshot();
    project.set_scale(dorian);
    CHECK_FALSE(project.snapshot(&shot) == shot);
    const ClipId after = project.create_midi_clip(track, 1).id;
    CHECK_FALSE(scale_at(project, 0));
    CHECK(scale_at(project, 1) == dorian);
    project.set_midi_clip_scale(after, Scale{.root = 11, .steps = 0b101});
    CHECK_THROWS_AS(project.set_midi_clip_scale(after, Scale{.steps = 0}), std::invalid_argument);

    const Project read = read_project_document(project_document(project), folder.path());
    CHECK(read.scale() == dorian);
    CHECK_FALSE(scale_at(read, 0));
    CHECK(scale_at(read, 1) == Scale{.root = 11, .steps = 0b101});
    project.restore(shot);
    CHECK_FALSE(project.scale());
}
