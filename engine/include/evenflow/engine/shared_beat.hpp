// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>

#include <optional>

namespace evenflow::engine {

// The beat that programs on the network share (SYNC-19), as one block has it.
struct SharedBeat {
    Tempo tempo;
    // Where it is when the block's first sample is heard, in ticks. Only where it is within a
    // bar means anything to the others.
    double ticks = 0.0;
    // How long the shared bars are; they begin at its multiples.
    Tick bar = 4 * ticks_per_quarter_note;
    // There is nobody else: playing starts at once, and the beat with it.
    bool alone = true;
    // One of the others has started, at so many ticks, or stopped (SYNC-21).
    std::optional<double> plays{};
    bool stops = false;
};

} // namespace evenflow::engine
