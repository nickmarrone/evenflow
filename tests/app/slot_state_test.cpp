// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/slot_state.hpp>

#include <catch2/catch_test_macros.hpp>

using evenflow::app::GridModel;
using evenflow::app::slot_state;
using evenflow::app::SlotState;

TEST_CASE("A Slot has one state at a time, the one that matters most", "[app][UI-70]")
{
    GridModel::SlotView slot;
    CHECK(slot_state(slot, false) == SlotState::empty);
    slot.stop_mark = true;
    CHECK(slot_state(slot, false) == SlotState::empty);

    slot = {.filled = true};
    CHECK(slot_state(slot, false) == SlotState::holds);
    slot.active = false;
    CHECK(slot_state(slot, false) == SlotState::off);
    slot = {.filled = true, .pending = true};
    CHECK(slot_state(slot, false) == SlotState::waits);

    // Launched again while it plays, it still plays.
    slot.playing = true;
    CHECK(slot_state(slot, false) == SlotState::plays);
    slot.stop_left = "0.2.2";
    CHECK(slot_state(slot, false) == SlotState::stops);
    slot.offline = true;
    CHECK(slot_state(slot, false) == SlotState::missing);
}

TEST_CASE("A Group's Slot is empty, holds clips or plays", "[app][UI-73]")
{
    CHECK(slot_state({}, true) == SlotState::group_empty);
    CHECK(slot_state({.filled = true}, true) == SlotState::group);
    CHECK(slot_state({.filled = true, .playing = true}, true) == SlotState::group_plays);
}
