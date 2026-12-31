// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/note_tools.hpp>
#include <evenflow/engine/scales.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// Making notes (NOTE-10). Each gives ordinary notes that satisfy valid_notes() and lie from
// `from` up to `to`; what would go on behind that is shortened. They throw
// std::invalid_argument for settings that are not possible.

// Hits spread as evenly as it goes over a number of steps, again and again.
struct MakeRhythm {
    static constexpr int most_steps = 64;

    std::uint8_t pitch = 60;
    int hits = 5; // 0 to `steps`
    int steps = 16; // 1 to most_steps
    int offset = 0; // so many steps later, round and round
    Tick step = ticks_per_quarter_note / 4;
    std::uint8_t velocity = 100;

    friend bool operator==(const MakeRhythm&, const MakeRhythm&) = default;
};
[[nodiscard]] std::vector<MidiNote> make_rhythm(const MakeRhythm& how, Tick from, Tick to);

// A walk at random over the pitches of a scale.
struct MakeLine {
    std::uint8_t low = 60; // the scale has a pitch from here to `high`
    std::uint8_t high = 72;
    Tick step = ticks_per_quarter_note / 4;
    int leap = 2; // the most that it goes at once, in steps of the scale, from 1 on
    int rests = 20; // in per cent of the steps
    std::uint8_t velocity = 100;

    friend bool operator==(const MakeLine&, const MakeLine&) = default;
};
[[nodiscard]] std::vector<MidiNote> make_line(const MakeLine& how, const Scale& scale, Tick from,
                                              Tick to, std::uint64_t seed);

// Chords of every second pitch of a scale, one after the other.
struct MakeChords {
    static constexpr int most_voices = 6;

    // On which steps of the scale they stand, from 1; those of the next octave go on from
    // there. Again and again.
    std::vector<int> on{1, 5, 6, 4};
    int voices = 3; // 1 to most_voices
    std::uint8_t low = 48; // the lowest root is not below it
    Tick step = 4 * ticks_per_quarter_note;
    std::uint8_t velocity = 100;

    friend bool operator==(const MakeChords&, const MakeChords&) = default;
};
// Throws std::out_of_range where a voice would be above the highest pitch.
[[nodiscard]] std::vector<MidiNote> make_chords(const MakeChords& how, const Scale& scale,
                                                Tick from, Tick to);

// The notes of a clip with these added, which are the chosen ones. They cut the others as one
// drawn by hand does.
[[nodiscard]] ChangedNotes with_made(std::span<const MidiNote> notes,
                                     std::span<const MidiNote> made);

} // namespace evenflow::engine
