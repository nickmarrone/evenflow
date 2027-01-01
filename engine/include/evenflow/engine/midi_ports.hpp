// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string>

namespace evenflow::engine {

// How far a port's timing offset may go either way, in milliseconds (SYNC-3).
inline constexpr double max_midi_offset_ms = 100.0;

// A MIDI input port of the device, for DeviceConnections::midi_inputs.
struct MidiInputPort {
    std::string name;
    // Its Track switch: whether its notes reach the tracks (SYNC-4).
    bool track = true;
    // Everything from the port counts as this many milliseconds later (SYNC-3).
    // A note cannot be played before it has arrived, so a negative offset leaves
    // the notes as they are.
    double offset_ms = 0.0;
    // Whether its controller is taken to send MPE, until it says so itself (MPE-1).
    bool mpe = false;
    // Its Sync switch: whether it is the clock source, whose clock gives the
    // tempo (SYNC-4, SYNC-10). At most one port is.
    bool sync = false;
    // Its Remote switch: whether controller mappings listen to it (MAP-1).
    bool remote = false;

    friend bool operator==(const MidiInputPort&, const MidiInputPort&) = default;
};

// A MIDI output port of the device, for DeviceConnections::midi_outputs.
struct MidiOutputPort {
    std::string name;
    // Its Sync switch: whether it sends clock (SYNC-1, SYNC-4).
    bool sync = false;
    // Everything on the port, clock and notes, leaves this many milliseconds
    // later than the audio it belongs to, or earlier if negative (SYNC-3).
    // Earlier means that everything else waits, for as long as the port sends
    // clock or is a track's output.
    double offset_ms = 0.0;

    friend bool operator==(const MidiOutputPort&, const MidiOutputPort&) = default;
};

} // namespace evenflow::engine
