// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>

namespace evenflow::engine {

// What changes the time of a whole clip of notes (NOTE-5): its notes, the curves of its
// controllers, and what of it plays and goes round. Project::reverse_midi_clip() and
// stretch_midi_clip() put them into the Project.

// The points mirrored within [0, length], so that they run backwards. What is behind `length`
// goes.
[[nodiscard]] AutomationPoints reversed_points(const AutomationPoints& points, Tick length);
// Turned round in time. Twice gives it back.
[[nodiscard]] MidiClip reversed_clip(const MidiClip& clip);
// `times` / `parts` as long. Halving what was doubled gives it back.
[[nodiscard]] MidiClip stretched_clip(const MidiClip& clip, Tick times, Tick parts);

} // namespace evenflow::engine
