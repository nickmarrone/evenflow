// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// When the block that modulation runs over is.

#include <evenflow/engine/musical_time.hpp>

namespace evenflow::engine {

// What the LFOs run by over a run of frames: time, and the transport.
struct ModulationTime {
    double seconds_per_frame = 0.0;
    // At the transport's tempo, whether or not it plays.
    double ticks_per_frame = 0.0;
    // Where the transport is at the first frame: in whole ticks, and how far into
    // the next.
    Tick tick = 0;
    double into_tick = 0.0;
    bool playing = false;
    // Playing starts with the first frame.
    bool starts = false;
    // The Project's bar length, for a cycle counted in bars.
    Tick ticks_per_bar = TimeSignature{}.ticks_per_bar();
};

} // namespace evenflow::engine
