// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// All that the audio and MIDI devices have, as the user set it up (IO, PRJ-5): it belongs to the
// computer and not to the Project, whose tracks and Devices name what they use of it.

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/cv_clock.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/main_outputs.hpp>
#include <evenflow/engine/midi_ports.hpp>
#include <evenflow/engine/outboard.hpp>

#include <optional>
#include <vector>

namespace evenflow::engine {

struct DeviceConnections {
    // The two outputs that Main goes to (TRK-13).
    MainOutputs main{};
    // The outputs that are marked as CV (CV-1). They carry nothing else.
    std::vector<CvOutput> cv_outputs{};
    // Those that tracks may go to (TRK-20). One may share Main's channels, which then carry
    // both (TRK-21).
    std::vector<HardwareOutput> hardware_outputs{};
    // Those that Audio Tracks may take in (TRK-31), and the Hardware CV ins (CV-36).
    std::vector<HardwareInput> hardware_inputs{};
    std::vector<CvInput> cv_inputs{};
    // The transport follows it, whatever the MIDI ports say, if the input it names is there
    // (SYNC-17).
    std::optional<CvClockSource> clock{};
    std::vector<MidiOutputPort> midi_outputs{};
    std::vector<MidiInputPort> midi_inputs{};
    // The gear that is cabled to the device (LAT-9).
    std::vector<Outboard> outboards{};

    friend bool operator==(const DeviceConnections&, const DeviceConnections&) = default;
};

} // namespace evenflow::engine
