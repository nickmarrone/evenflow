// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/devices.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

// Gear that Evenflow plays and hears (LAT-9): the outputs and inputs that belong to it, which is
// a setting of the computer (PRJ-5). While it is in time and a track takes in what it sounds
// like, all that goes to it leaves earlier than Main's sound of the same musical time, so that
// what comes back is in time with the mix (LAT-10, LAT-11).
struct Outboard {
    std::string name;
    std::vector<std::uint32_t> outputs{}; // channels, for sound and for CV
    std::vector<std::string> midi_outputs{};
    std::vector<std::uint32_t> inputs{}; // channels
    bool in_time = true;
    // From a block that is written for its outputs to the one that brings the answer: the round
    // trip of the device, and what the gear takes itself. At least 0.
    std::int64_t trip_frames = 0;

    friend bool operator==(const Outboard&, const Outboard&) = default;
};

struct CvOutput;
struct HardwareOutput;

// The one that a Hardware Device, or a pitch and gate device with an audio input, plays: it has
// the port, the output or one of the CV outputs that is sent to (HWD-10). Null if none does.
[[nodiscard]] const Outboard* outboard_of(const Device& device,
                                          std::span<const Outboard> outboards,
                                          std::span<const CvOutput> cv_outputs,
                                          std::span<const HardwareOutput> outputs) noexcept;

// Throws std::invalid_argument, naming `where`, unless each has a name of its own and no output,
// port or input is in two, or twice in one, or a trip is not from 0 to `max_trip` frames.
void check_outboards(std::span<const Outboard> outboards, std::int64_t max_trip,
                     const char* where);

} // namespace evenflow::engine
