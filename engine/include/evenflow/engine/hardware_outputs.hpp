// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace evenflow::engine {

// An output of the audio device that a track may go to (TRK-20), by the name the
// user gave it (IO-4): a stereo pair, or one channel. Channels are counted from 0.
// A mono output gets both sides of what goes to it at -6 dB (TRK-21).
struct HardwareOutput {
    std::string name;
    std::uint32_t left = 0;
    std::optional<std::uint32_t> right; // none for a mono output

    friend bool operator==(const HardwareOutput&, const HardwareOutput&) = default;
};

// An input of the audio device that a track may take in (TRK-31), described in the same
// way. A mono input goes to both sides of the track as it is.
struct HardwareInput {
    std::string name;
    std::uint32_t left = 0;
    std::optional<std::uint32_t> right;
    // How long the way out of the device and in again here takes (LAT-6), for a Hardware
    // Device (HWD-7).
    std::int64_t trip_frames = 0;

    friend bool operator==(const HardwareInput&, const HardwareInput&) = default;
};

} // namespace evenflow::engine
