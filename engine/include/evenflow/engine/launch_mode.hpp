// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>

namespace evenflow::engine {

// What pressing and releasing a Slot's own launch control does with its clip
// (GRID-30). A launch from a Scene or a Group's Slot is always a trigger (GRID-35).
enum class LaunchMode : std::uint8_t {
    trigger, // launches it (GRID-31)
    gate,    // plays it while held (GRID-32)
    toggle,  // launches it, or stops it if it plays (GRID-33)
    repeat,  // launches it, again on every boundary while held (GRID-34)
};

} // namespace evenflow::engine
