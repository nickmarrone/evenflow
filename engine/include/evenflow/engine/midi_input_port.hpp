// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string>

namespace evenflow::engine {

// A MIDI input port of the device, for Engine::set_midi_inputs().
struct MidiInputPort {
    std::string name;
    // Its Track switch: whether its notes reach the tracks (SYNC-4).
    bool track = true;
};

} // namespace evenflow::engine
