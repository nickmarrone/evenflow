// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_note.hpp>

#include <bitset>
#include <cstddef>
#include <optional>

namespace evenflow::engine {

// What goes through a MIDI effect, for its card (UI-162): the notes that sound, or did since it
// was last asked, as they come in and as they go out.
struct MidiEffectNotes {
    using Pitches = std::bitset<MidiNote::max_pitch + 1U>;
    Pitches in;
    Pitches out;
    // The step of an Arpeggiator's pattern that it is on, while it plays.
    std::optional<std::size_t> step;

    friend bool operator==(const MidiEffectNotes&, const MidiEffectNotes&) = default;
};

} // namespace evenflow::engine
