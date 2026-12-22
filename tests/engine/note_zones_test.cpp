// SPDX-License-Identifier: AGPL-3.0-or-later

// Which notes get past the zones of Layers, and how hard (STK-20, STK-21). What an
// Instrument hears of them is in tests/plugins/instrument_stack_playback_test.cpp.

#include "../../engine/src/note_zones.hpp"

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace evenflow::engine;

TEST_CASE("A note gets past a zone it is in, both ends included", "[engine][STK-20]")
{
    const std::vector<NoteZones> zones{
        {.keys = {.low = 48, .high = 60}, .velocities = {.low = 40, .high = 80}}};
    CHECK(velocity_past(zones, 48, 40) == 40);
    CHECK(velocity_past(zones, 60, 80) == 80);
    CHECK(velocity_past(zones, 47, 60) == 0);
    CHECK(velocity_past(zones, 61, 60) == 0);
    CHECK(velocity_past(zones, 50, 39) == 0);
    CHECK(velocity_past(zones, 50, 81) == 0);
    // Any note gets past none, and past the whole range.
    CHECK(velocity_past({}, 0, 1) == 1);
    const std::vector<NoteZones> whole(1);
    CHECK(velocity_past(whole, 0, 1) == 1);
    CHECK(velocity_past(whole, 127, 127) == 127);
}

TEST_CASE("Over a fade the velocity rises from 1 to the note's own", "[engine][STK-21]")
{
    const std::vector<NoteZones> up{{.keys = {.low = 48, .high = 72, .fade_low = 12}}};
    CHECK(velocity_past(up, 48, 101) == 1);
    CHECK(velocity_past(up, 51, 101) == 26);
    CHECK(velocity_past(up, 54, 101) == 51);
    CHECK(velocity_past(up, 60, 101) == 101);
    CHECK(velocity_past(up, 72, 101) == 101);
    const std::vector<NoteZones> down{{.keys = {.low = 36, .high = 60, .fade_high = 12}}};
    CHECK(velocity_past(down, 60, 101) == 1);
    CHECK(velocity_past(down, 48, 101) == 101);
    // Where the one falls and the other rises they add up to the note's own, and the 1
    // that each starts from.
    for (int key = 48; key <= 60; ++key) {
        const auto pitch = static_cast<std::uint8_t>(key);
        CHECK(velocity_past(up, pitch, 97) + velocity_past(down, pitch, 97) == 98);
    }
    const std::vector<NoteZones> velocities{
        {.velocities = {.low = 61, .high = 127, .fade_low = 20}}};
    CHECK(velocity_past(velocities, 60, 61) == 1);
    CHECK(velocity_past(velocities, 60, 71) == 36);
    CHECK(velocity_past(velocities, 60, 81) == 81);
}

TEST_CASE("The zones of a Stack in a Layer take what the outer ones pass on",
          "[engine][STK-20][STK-21]")
{
    std::vector<NoteZones> zones{{.keys = {.low = 48, .high = 72, .fade_low = 12}},
                                 {.velocities = {.low = 60, .high = 127}}};
    CHECK(velocity_past(zones, 60, 101) == 101);
    CHECK(velocity_past(zones, 54, 101) == 0); // 51 by then
    zones[1].velocities = {.low = 1, .high = 59};
    CHECK(velocity_past(zones, 54, 101) == 51);
}
