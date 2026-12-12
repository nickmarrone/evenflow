// SPDX-License-Identifier: AGPL-3.0-or-later

// When an edited Project reaches the engine: at once, or, in a drag, now and
// then, and never losing the last edit.

#include <evenflow/app/engine_hand_over.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <stdexcept>

using evenflow::app::EngineHandOver;
using namespace std::chrono_literals;

namespace {

struct Rig {
    std::chrono::steady_clock::time_point now{};
    int handed_over = 0;
    bool fails = false;
    EngineHandOver hand_over{[this] {
                                 if (fails) {
                                     throw std::runtime_error("the engine refused it");
                                 }
                                 ++handed_over;
                             },
                             [this] { return now; }};
};

} // namespace

TEST_CASE("A drag hands over at most once an interval, and its last edit always",
          "[app][AUD-42][RT-2]")
{
    Rig rig;
    rig.hand_over.soon(50ms);
    CHECK(rig.handed_over == 1); // the first at once
    rig.now += 20ms;
    rig.hand_over.soon(50ms);
    rig.hand_over.poll();
    CHECK(rig.handed_over == 1);
    rig.now += 20ms;
    rig.hand_over.soon(50ms);
    rig.now += 10ms; // 50 ms after the last hand-over, not the last edit
    rig.hand_over.poll();
    CHECK(rig.handed_over == 2);
    rig.now += 1s;
    rig.hand_over.poll(); // nothing is held back
    CHECK(rig.handed_over == 2);
}

TEST_CASE("A drag that is to settle hands over once it is still", "[app][AUD-43][RT-2]")
{
    Rig rig;
    rig.now += 1s;
    for (int step = 0; step < 5; ++step) {
        rig.hand_over.soon(250ms, true);
        rig.now += 200ms;
        rig.hand_over.poll();
        CHECK(rig.handed_over == 0);
    }
    rig.now += 50ms;
    rig.hand_over.poll();
    CHECK(rig.handed_over == 1);

    SECTION("and the next drag goes by its own interval")
    {
        rig.now += 20ms;
        rig.hand_over.soon(50ms);
        CHECK(rig.handed_over == 1);
        rig.hand_over.poll();
        CHECK(rig.handed_over == 1);
        rig.now += 30ms;
        rig.hand_over.poll();
        CHECK(rig.handed_over == 2);
    }
}

TEST_CASE("An edit handed over at once takes what was held back with it", "[app][RT-2]")
{
    Rig rig;
    rig.hand_over.soon(50ms);
    rig.hand_over.soon(50ms);
    rig.hand_over.now();
    CHECK(rig.handed_over == 2);
    rig.now += 1s;
    rig.hand_over.poll();
    CHECK(rig.handed_over == 2);
}

TEST_CASE("A hand-over that fails while polling is tried again by the next edit", "[app][RT-2]")
{
    Rig rig;
    rig.hand_over.soon(50ms);
    rig.hand_over.soon(50ms);
    rig.now += 50ms;
    rig.fails = true;
    CHECK_NOTHROW(rig.hand_over.poll());
    rig.fails = false;
    rig.hand_over.poll(); // not again and again
    CHECK(rig.handed_over == 1);
    rig.now += 50ms;
    rig.hand_over.soon(50ms);
    CHECK(rig.handed_over == 2);

    // Who makes an edit is told that it failed.
    rig.fails = true;
    CHECK_THROWS_AS(rig.hand_over.now(), std::runtime_error);
}

TEST_CASE("What is put off is handed over by the next poll", "[app][RT-2]")
{
    Rig rig;
    rig.hand_over.later();
    CHECK(rig.handed_over == 0);
    rig.hand_over.poll();
    CHECK(rig.handed_over == 1);
    rig.hand_over.soon(50ms);
    rig.hand_over.later(); // overtakes a drag's interval
    rig.hand_over.poll();
    CHECK(rig.handed_over == 2);
}
