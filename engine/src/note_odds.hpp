// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Which notes of a clip play at a pass, and how loud (NOTE-6, NOTE-7): drawn as it plays, and
// the same for the same pass, wherever in it the playing begins.

#include <evenflow/engine/groove.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// What is left to chance of a note that plays.
struct NoteOdds {
    // It plays if what is drawn for `series` is from `low` to below `high`, of 0 to 1. The
    // repeats of a note have one series, and so have the notes of a group, each with its share.
    std::uint64_t series = 0;
    double low = 0.0;
    double high = 1.0;
    std::uint64_t velocity_series = 0;
    std::uint8_t velocity_spread = 0;
};

// The notes of a clip that can play, with each repeat as a note of its own, in note_order().
struct PlayedNotes {
    std::vector<MidiNote> notes;
    std::vector<NoteOdds> odds; // of each of them; empty where nothing is left to chance
};
// `from` and `to`: what of the clip can play. A group chooses among the notes that start there.
[[nodiscard]] PlayedNotes played_notes(std::span<const MidiNote> notes, Tick from, Tick to);

// How far the groove of a clip moves one of its notes (GRV-3).
struct NoteMove {
    double ticks = 0.0; // times the Project's amount, as is what is random
    double random = 0.0; // at most, either way
    std::uint64_t series = 0;
};
// Of one, whose velocity it leaves.
[[nodiscard]] NoteMove move_of(const MidiNote& note, const Groove& groove, const GrooveUse& use,
                               Tick begins) noexcept;
// Of each of `played.notes`, whose velocities it changes. `begins`: where in the clip the groove
// begins.
[[nodiscard]] std::vector<NoteMove> grooved(PlayedNotes& played, const Groove& groove,
                                            const GrooveUse& use, Tick begins);
// How far it moves a cut of an audio clip at `tick`, at an amount of 1; what is random is the
// same each time.
[[nodiscard]] double cut_moved(const Groove& groove, const GrooveUse& use, double tick,
                               Tick begins) noexcept;
// The farthest that one of them goes, at the highest amount.
[[nodiscard]] Tick reach_of(std::span<const NoteMove> moves) noexcept;
[[nodiscard]] double ticks_moved(const NoteMove& move, std::uint64_t pass, double amount) noexcept
    EVENFLOW_REALTIME;

// One time through a clip: `began` on that tick of the transport, had it been played from
// where the pass begins, after that many jumps of the transport.
struct ClipPass {
    std::uint64_t clip = 0;
    Tick began = 0;
    std::uint64_t jumps = 0;
    [[nodiscard]] std::uint64_t place() const noexcept EVENFLOW_REALTIME;
};

[[nodiscard]] bool plays(const NoteOdds& odds, std::uint64_t pass) noexcept EVENFLOW_REALTIME;
// What is added to its velocity.
[[nodiscard]] int velocity_drawn(const NoteOdds& odds, std::uint64_t pass) noexcept
    EVENFLOW_REALTIME;

} // namespace evenflow::engine
