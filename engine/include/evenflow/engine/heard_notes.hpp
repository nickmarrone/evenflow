// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <vector>

namespace evenflow::engine {

// The notes that a MIDI clip plays in its first `length` ticks, each time round its loop as
// notes of their own, in ticks from where the clip begins. Those that are switched off are not
// among them.
[[nodiscard]] std::vector<MidiNote> heard_notes(const TimelineClip& clip, const TempoMap& song,
                                                Tick length);

} // namespace evenflow::engine
