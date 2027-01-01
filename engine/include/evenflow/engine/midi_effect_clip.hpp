// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>

namespace evenflow::engine {

// What the MIDI effects that `track`'s chain begins with make of `clip` (MFX-4), as it is heard
// at the Project's first tempo when it plays once from its start to its end: with its groove,
// and with what is left to chance as it was drawn. Settings are as they stand, without
// modulation. What sounds at the end is ended there.
[[nodiscard]] MidiClip clip_through_effects(const Project& project, const Track& track,
                                            const MidiClip& clip);

} // namespace evenflow::engine
