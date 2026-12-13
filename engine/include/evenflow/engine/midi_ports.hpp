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

// A MIDI output port of the device, for Engine::set_midi_outputs().
struct MidiOutputPort {
    std::string name;
    // Its Sync switch: whether it sends clock (SYNC-1, SYNC-4).
    bool sync = false;
};

} // namespace evenflow::engine
