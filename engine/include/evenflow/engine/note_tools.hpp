// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/groove.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/scales.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// The tools that work on several notes of a clip at once (NOTE-1 to NOTE-5). Each takes the
// notes of the clip, which satisfy valid_notes(), and the indices of those it works on, and
// gives the notes that the clip has afterwards, which satisfy it too. No note is lost where
// two of one pitch would start together: the one that had the longer way stays where it was.
// One that reaches into the next of its pitch is shortened.
//
// They change nothing themselves: Project::set_midi_notes() takes what they give.
struct ChangedNotes {
    std::vector<MidiNote> notes;
    std::vector<MidiNote> chosen; // of `notes`, those worked on, or made of them

    friend bool operator==(const ChangedNotes&, const ChangedNotes&) = default;
};

// No tool makes a note shorter than this, except where the next of its pitch begins sooner.
inline constexpr Tick least_note_length = ticks_per_quarter_note / 32;

struct QuantizeNotes {
    Tick step = ticks_per_quarter_note / 4;
    bool starts = true; // a note keeps its length
    bool ends = false;
    double strength = 1.0; // how much of the way they go, 0 to 1
    // Where every second step is, as a share of two of them: 0.5 to 0.75.
    double swing = 0.5;
    // What is nearer to a step than this share of one is left as it is, 0 to 0.5.
    double leave = 0.0;

    friend bool operator==(const QuantizeNotes&, const QuantizeNotes&) = default;
};
// The step, with its swing, that is nearest to `tick`; the earlier one if two are.
[[nodiscard]] Tick nearest_step(Tick tick, const QuantizeNotes& how) noexcept;
// No note is moved to `length`, the end of the clip, or behind it.
[[nodiscard]] ChangedNotes quantize_notes(std::span<const MidiNote> notes,
                                          std::span<const std::size_t> chosen,
                                          const QuantizeNotes& how, Tick length);

// Puts those that start from `from` up to `to` where a groove has them heard (GRV-5), with the
// Project's `amount`; what is random is as in one time through. `begins`: where in the clip the
// groove begins. The repeats of a note go along with it.
[[nodiscard]] ChangedNotes groove_notes(std::span<const MidiNote> notes, const Groove& groove,
                                        const GrooveUse& use, Tick begins, Tick from, Tick to,
                                        double amount);

struct HumanizeNotes {
    Tick starts = 0; // at most this far, earlier or later
    int velocities = 0; // at most so much softer or harder

    friend bool operator==(const HumanizeNotes&, const HumanizeNotes&) = default;
};
// Another `seed` gives another result.
[[nodiscard]] ChangedNotes humanize_notes(std::span<const MidiNote> notes,
                                          std::span<const std::size_t> chosen,
                                          const HumanizeNotes& how, Tick length,
                                          std::uint64_t seed);

// Cuts in two those that sound at `tick`.
[[nodiscard]] ChangedNotes split_notes_at(std::span<const MidiNote> notes,
                                          std::span<const std::size_t> chosen, Tick tick);
// Cuts each into so many parts, as equal as ticks allow. One with fewer ticks stays whole.
[[nodiscard]] ChangedNotes split_notes_into(std::span<const MidiNote> notes,
                                            std::span<const std::size_t> chosen,
                                            std::size_t parts);

// Makes one of neighbours of the same pitch: all of the first one's but its length, which goes
// to the end of the last. Over a gap only with `across_gaps`; never over one that is not chosen.
[[nodiscard]] ChangedNotes join_notes(std::span<const MidiNote> notes,
                                      std::span<const std::size_t> chosen, bool across_gaps);

// Switches them off, or on again (NOTE-3).
[[nodiscard]] ChangedNotes switch_notes(std::span<const MidiNote> notes,
                                        std::span<const std::size_t> chosen, bool off);

// Takes their expression out, or leaves only the points it needs to stay within `tolerance` of
// what it was, as a part of its range (MPE-4).
[[nodiscard]] ChangedNotes clear_expression(std::span<const MidiNote> notes,
                                            std::span<const std::size_t> chosen);
[[nodiscard]] ChangedNotes thin_expression(std::span<const MidiNote> notes,
                                           std::span<const std::size_t> chosen, double tolerance);

// What of them is left to chance (NOTE-6), each held to what there is: MidiNote::chance,
// velocity_spread and repeats.
[[nodiscard]] ChangedNotes set_chance(std::span<const MidiNote> notes,
                                      std::span<const std::size_t> chosen, int chance);
[[nodiscard]] ChangedNotes set_velocity_spread(std::span<const MidiNote> notes,
                                               std::span<const std::size_t> chosen, int spread);
[[nodiscard]] ChangedNotes set_repeats(std::span<const MidiNote> notes,
                                       std::span<const std::size_t> chosen, int repeats);
// Puts them in a group of their own (NOTE-7), out of those they were in, or in none.
[[nodiscard]] ChangedNotes group_notes(std::span<const MidiNote> notes,
                                       std::span<const std::size_t> chosen, bool together);

// Puts `others`, notes of any clip, among these, the first of them at `at` and the others as far
// behind it as they were (NOTE-12). They cut what they come to as a note that is dragged does.
// Each of their groups becomes one that is not among `notes`. Those that would start at
// `length`, the end of the clip, or behind it are left out, and one that reaches over it is
// shortened. `chosen` are those that were put.
[[nodiscard]] ChangedNotes put_notes(std::span<const MidiNote> notes,
                                     std::span<const MidiNote> others, Tick at, Tick length);

// ---- Transforms (NOTE-5) ----------------------------------------------------------------
//
// Those that give notes another pitch cut what they come to as a note that is dragged does
// (place_notes()), and throw std::out_of_range where one would leave the pitches there are.

[[nodiscard]] ChangedNotes transpose_notes(std::span<const MidiNote> notes,
                                           std::span<const std::size_t> chosen, int semitones);
// By steps of the scale (moved_in()).
[[nodiscard]] ChangedNotes transpose_notes_in(const Scale& scale, std::span<const MidiNote> notes,
                                              std::span<const std::size_t> chosen, int steps);
// Turned upside down: what was as far above `low` as another below `high` changes places with
// it. The same pitch twice is an axis. Twice gives them back.
[[nodiscard]] ChangedNotes invert_notes(std::span<const MidiNote> notes,
                                        std::span<const std::size_t> chosen, int low, int high);
// Each to the nearest pitch of the scale (nearest_in()). Of two that come to be one, one stays.
[[nodiscard]] ChangedNotes fit_notes(const Scale& scale, std::span<const MidiNote> notes,
                                     std::span<const std::size_t> chosen);

// Turned round in time within [from, to): twice gives them back. What reaches beyond is cut.
[[nodiscard]] ChangedNotes reverse_notes(std::span<const MidiNote> notes,
                                         std::span<const std::size_t> chosen, Tick from, Tick to);
// Times and lengths from `from` on become `times` / `parts` of what they were.
[[nodiscard]] ChangedNotes stretch_notes(std::span<const MidiNote> notes,
                                         std::span<const std::size_t> chosen, Tick from,
                                         Tick times, Tick parts);
// Each lasts until the next of them starts. The last ones stay as they are.
[[nodiscard]] ChangedNotes make_legato(std::span<const MidiNote> notes,
                                       std::span<const std::size_t> chosen);
[[nodiscard]] ChangedNotes set_lengths(std::span<const MidiNote> notes,
                                       std::span<const std::size_t> chosen, Tick length);

// Velocities by a percentage and then a step more, held to 1..127.
[[nodiscard]] ChangedNotes change_velocities(std::span<const MidiNote> notes,
                                             std::span<const std::size_t> chosen, double percent,
                                             int more);
// Along a line from the first of them to the last.
[[nodiscard]] ChangedNotes draw_velocities(std::span<const MidiNote> notes,
                                           std::span<const std::size_t> chosen, int first,
                                           int last);

} // namespace evenflow::engine
