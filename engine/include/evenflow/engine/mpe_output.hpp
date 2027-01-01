// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>

namespace evenflow::engine {

// How notes go out as MPE (MPE-9): each on a channel of its own beside the zone's first.
struct MpeOutput {
    static constexpr std::uint8_t most_channels = 15;
    static constexpr std::uint8_t most_range = 96;

    bool upper = false; // the zone: from channel 16 down, and not from 1 up
    std::uint8_t channels = most_channels; // for notes
    std::uint8_t range = 48;               // of a note's bend, in semitones

    friend constexpr bool operator==(const MpeOutput&, const MpeOutput&) noexcept = default;
};

} // namespace evenflow::engine
