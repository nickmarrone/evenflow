// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// All that the audio and MIDI devices have, as the user set it up (IO, PRJ-5): it belongs to the
// computer and not to the Project, whose tracks and Devices name what they use of it.

#include <evenflow/engine/controller_mapping.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/cv_clock.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/main_outputs.hpp>
#include <evenflow/engine/midi_ports.hpp>
#include <evenflow/engine/outboard.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace evenflow::engine {

struct DeviceConnections {
    // The two outputs that Main goes to (TRK-13).
    MainOutputs main{};
    // The two that the headphones are on, if any: none of Main's, and no CV output (CUE-1).
    std::optional<MainOutputs> cue{};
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
    static constexpr std::size_t max_midi_inputs = 64;
    std::vector<MidiInputPort> midi_inputs{};
    // What triggers commands, on the MIDI inputs that are there and have Remote on (MAP-9).
    std::vector<ControlTrigger> triggers{};
    // The gear that is cabled to the device (LAT-9).
    std::vector<Outboard> outboards{};

    friend bool operator==(const DeviceConnections&, const DeviceConnections&) = default;
};

// Throws std::invalid_argument if they cannot be: if Main's two are the same channel or a CV
// output has one of them, and the same for the cue output, which shares none with Main; for a name that is empty or used twice among those of a kind, and a
// channel that two hardware or CV inputs or outputs use; for a span that is not a positive finite
// number of volts, a calibration, test level or pitch table that is none; for an offset beyond
// max_midi_offset_ms, more than one clock source among the MIDI inputs or more than
// max_midi_inputs of them; for a clock with another number of pulses than the choices; and for
// Outboards that check_outboards() refuses.
void check_connections(const DeviceConnections& connections, std::int64_t most_trip_frames);

// The Hardware CV ins that the transport follows; none if the clock's is not there.
[[nodiscard]] std::optional<CvClockInputs> clock_inputs(const DeviceConnections& connections);

} // namespace evenflow::engine
