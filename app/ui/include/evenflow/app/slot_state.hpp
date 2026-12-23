// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/grid_model.hpp>

#include <cstdint>

namespace evenflow::app {

// The states in which a Slot looks different (UI-70), besides being selected or having the
// focus.
enum class SlotState : std::uint8_t {
    empty,       // with or without a stop mark
    holds,       // a clip that does not play
    waits,       // to start
    plays,
    stops,       // plays, and waits to stop
    off,         // its clip is switched off
    missing,     // its clip's file is not there, or cannot be used
    group_empty, // no track of the Group has a clip here (UI-73)
    group,
    group_plays,
};

[[nodiscard]] inline SlotState slot_state(const GridModel::SlotView& slot, bool group)
{
    if (group) {
        return !slot.filled   ? SlotState::group_empty
               : slot.playing ? SlotState::group_plays
                              : SlotState::group;
    }
    if (!slot.filled) {
        return SlotState::empty;
    }
    // A missing file matters more than what the clip does without it (AUD-50).
    if (slot.offline) {
        return SlotState::missing;
    }
    if (slot.playing) {
        return slot.stop_left.empty() ? SlotState::plays : SlotState::stops;
    }
    return slot.pending ? SlotState::waits : slot.active ? SlotState::holds : SlotState::off;
}

} // namespace evenflow::app
