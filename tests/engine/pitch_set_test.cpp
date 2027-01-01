// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../../engine/src/pitch_set.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

using evenflow::engine::PitchSet;

namespace {

// for_each() is real-time code, so what it calls may not allocate.
std::vector<int> room_for_all()
{
    std::vector<int> all;
    all.reserve(128);
    return all;
}

std::vector<int> all_of(const PitchSet& set)
{
    std::vector<int> all = room_for_all();
    set.for_each([&all](std::uint8_t pitch) { all.push_back(pitch); });
    return all;
}

} // namespace

TEST_CASE("A set of pitches goes through those in it from the lowest up", "[engine][PERF-23]")
{
    PitchSet set;
    CHECK(set.empty());
    CHECK(all_of(set).empty());
    for (const int pitch : {127, 64, 0, 63, 60, 64}) {
        set.add(static_cast<std::uint8_t>(pitch));
    }
    CHECK(all_of(set) == std::vector{0, 60, 63, 64, 127});
    CHECK(set.has(63));
    CHECK_FALSE(set.has(62));
    set.remove(63);
    set.remove(62); // which is not in it
    CHECK(all_of(set) == std::vector{0, 60, 64, 127});

    std::vector<int> seen = room_for_all();
    set.for_each([&](std::uint8_t pitch) {
        seen.push_back(pitch);
        set.remove(pitch);
    });
    CHECK(seen == std::vector{0, 60, 64, 127});
    CHECK(set.empty());
}
