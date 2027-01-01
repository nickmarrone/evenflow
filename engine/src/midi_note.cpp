// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/midi_note.hpp>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace evenflow::engine {

void MidiNote::cut_front(Tick by)
{
    curves = by > 0 ? curves.part(by, std::max(length, by + 1)) : curves.later(-by);
    start += by;
    length -= by;
}

bool valid_notes(std::span<const MidiNote> notes) noexcept
{
    // The last note of each pitch seen so far; in start order, it is the only
    // one a later note of that pitch can overlap.
    std::array<const MidiNote*, MidiNote::max_pitch + 1U> last{};
    for (std::size_t n = 0; n < notes.size(); ++n) {
        const MidiNote& note = notes[n];
        if (!note.valid()) {
            return false;
        }
        if (n > 0 && !note_order(notes[n - 1], note)) {
            return false;
        }
        const MidiNote*& before = last[note.pitch];
        if (before != nullptr && before->end() > note.start) {
            return false;
        }
        before = &note;
    }
    return true;
}

void add_note(std::vector<MidiNote>& notes, const MidiNote& note)
{
    if (!note.valid()) {
        throw std::invalid_argument("a note's pitch is 0 to 127, its velocity 1 to 127, and it "
                                    "starts at tick 0 or later and lasts longer than nothing");
    }
    std::vector<MidiNote> result;
    result.reserve(notes.size() + 1);
    for (MidiNote other : notes) {
        if (other.pitch == note.pitch) {
            if (other.start >= note.start && other.start < note.end()) {
                continue; // the new note covers its start: it is removed
            }
            if (other.start < note.start && other.end() > note.start) {
                other.length = note.start - other.start; // shortened
            }
        }
        result.push_back(other);
    }
    result.insert(std::ranges::upper_bound(result, note, note_order), note);
    notes = std::move(result);
}

void place_notes(std::vector<MidiNote>& notes, std::span<const NotePlacement> placements,
                 bool copy)
{
    std::vector<bool> lifted(notes.size(), false);
    std::vector<MidiNote> landing;
    landing.reserve(placements.size());
    for (const NotePlacement& placement : placements) {
        if (placement.index >= notes.size()) {
            throw std::out_of_range("no such note");
        }
        if (!placement.note.valid()) {
            throw std::invalid_argument("a note's pitch is 0 to 127, its velocity 1 to 127, and "
                                        "it starts at tick 0 or later and lasts longer than "
                                        "nothing");
        }
        if (!copy && lifted[placement.index]) {
            throw std::invalid_argument("a note is placed once");
        }
        lifted[placement.index] = true;
        landing.push_back(placement.note);
    }
    std::vector<MidiNote> result;
    result.reserve(notes.size() + landing.size());
    for (std::size_t index = 0; index < notes.size(); ++index) {
        if (copy || !lifted[index]) {
            result.push_back(notes[index]);
        }
    }
    std::ranges::stable_sort(landing, note_order);
    for (const MidiNote& note : landing) {
        add_note(result, note);
    }
    notes = std::move(result);
}

void normalize_notes(std::vector<MidiNote>& notes)
{
    std::erase_if(notes, [](const MidiNote& note) { return !note.valid(); });
    std::ranges::stable_sort(notes, note_order);
    // In start order, only the previous note of a pitch can overlap the next.
    std::array<std::ptrdiff_t, MidiNote::max_pitch + 1U> last;
    last.fill(-1);
    std::vector<MidiNote> kept;
    kept.reserve(notes.size());
    for (const MidiNote& note : notes) {
        std::ptrdiff_t& before = last[note.pitch];
        if (before >= 0) {
            MidiNote& previous = kept[static_cast<std::size_t>(before)];
            if (previous.end() > note.start) {
                if (previous.start == note.start) {
                    previous = note; // the later note wins where both start together
                    continue;
                }
                previous.length = note.start - previous.start;
            }
        }
        before = static_cast<std::ptrdiff_t>(kept.size());
        kept.push_back(note);
    }
    notes = std::move(kept);
}

} // namespace evenflow::engine
