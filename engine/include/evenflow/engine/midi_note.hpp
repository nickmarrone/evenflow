// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/note_curves.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// A note in a MIDI clip (MID-3): a pitch from 0 to 127, a start and a length
// in ticks within the clip, and a velocity from 1 to 127.
struct MidiNote {
    static constexpr std::uint8_t max_pitch = 127;
    static constexpr std::uint8_t min_velocity = 1;
    static constexpr std::uint8_t max_velocity = 127;
    static constexpr std::uint8_t max_chance = 100;
    static constexpr std::uint8_t max_repeats = 16;

    std::uint8_t pitch = 60;
    Tick start = 0;
    Tick length = ticks_per_quarter_note;
    std::uint8_t velocity = 100;
    // Switched off, it stays in the clip and makes no sound (NOTE-3).
    bool off = false;
    // With which it plays at each pass, in per cent (NOTE-6). In a group, its weight among them.
    std::uint8_t chance = max_chance;
    // The most that is added to its velocity at random, for each of its repeats anew.
    std::uint8_t velocity_spread = 0;
    // How often it is played within its length, each time as long as the others.
    std::uint8_t repeats = 1;
    // Of the notes of a clip with the same number one plays at each pass (NOTE-7); 0 is none.
    std::uint16_t group = 0;
    // How fast its key is let go (MPE-2).
    static constexpr std::uint8_t usual_release = 64;
    std::uint8_t release = usual_release;
    // Its Bend, Pressure and Slide, from its start on (MPE-2).
    NoteCurves curves{};

    // Whether the note's own values are in range (MID-3): the pitch and
    // velocity are MIDI values, it starts at tick 0 or later and lasts
    // longer than nothing, and its chance, spread and repeats are possible ones.
    [[nodiscard]] bool valid() const noexcept
    {
        return pitch <= max_pitch && velocity >= min_velocity && velocity <= max_velocity
               && start >= 0 && length > 0 && chance <= max_chance
               && velocity_spread <= max_velocity && repeats >= 1 && repeats <= max_repeats
               && release <= max_velocity;
    }
    // The tick after the note's last.
    [[nodiscard]] Tick end() const noexcept { return start + length; }

    // It starts `by` later and ends where it did: what its curves did until then is cut off. Or
    // earlier, with `by` below 0, and they stay where they are in time.
    void cut_front(Tick by);

    friend bool operator==(const MidiNote&, const MidiNote&) = default;
};

// The order a clip keeps its notes in: by start, then by pitch.
[[nodiscard]] inline bool note_order(const MidiNote& a, const MidiNote& b) noexcept
{
    return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
}

// Whether `notes` is a clip's notes (MID-3): each valid, in note_order() with
// no two alike, and no two of the same pitch overlapping.
[[nodiscard]] bool valid_notes(std::span<const MidiNote> notes) noexcept;

// Adds `note` to `notes`, which must satisfy valid_notes(), and keeps it
// true (MID-25): a note of the same pitch that starts where `note` lasts is
// removed; one that `note` starts inside is shortened to end where `note`
// starts. Throws std::invalid_argument, changing nothing, unless `note` is
// valid().
void add_note(std::vector<MidiNote>& notes, const MidiNote& note);

// One note of a clip, by its index in the clip's notes, and what it becomes.
struct NotePlacement {
    std::size_t index = 0;
    MidiNote note;
};

// Moves, resizes or copies notes of `notes`, which must satisfy valid_notes(),
// as one change that keeps it true (MID-3, MID-25). Each placement says the
// note at its index is now `note`; with `copy` the original stays and `note`
// is a new one. The notes being placed are first taken out, so they never
// cut each other where they were; they are then laid down in start order the
// way add_note() does it, each cutting the notes it covers. Throws
// std::out_of_range for an index past the last note and std::invalid_argument
// for an index given twice or a note that is not valid(); `notes` is then
// unchanged.
void place_notes(std::vector<MidiNote>& notes, std::span<const NotePlacement> placements,
                 bool copy);

// Makes any list of notes (as read from a file) satisfy valid_notes(): drops
// the notes that are not valid(), sorts the rest, and where notes of one
// pitch overlap, the later one wins as add_note() has it.
void normalize_notes(std::vector<MidiNote>& notes);

} // namespace evenflow::engine
