// SPDX-License-Identifier: AGPL-3.0-or-later

// The steps of the High quality stretchers that the next block needs are left for
// the time after the block before it, for any thread to do (PERF-1, ADR 0016).

#include "stretch_rig.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numeric>
#include <span>
#include <thread>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::stretch_rig;

namespace {

void do_steps(std::span<Stretcher* const> waiting)
{
    for (Stretcher* const stretcher : waiting) {
        stretcher->do_step();
    }
}

void launch_at_once(Rig& rig, std::size_t clip = 0)
{
    rig.play(1, [&](Tick now) { rig.player.launch(rig.clips[clip], now, 0); });
}

// A clip that plays, launched again, changed for the other, stopped and launched
// once more, at three tempos.
void play_session(Rig& rig)
{
    launch_at_once(rig);
    rig.play(300);
    rig.transport.set_tempo(Tempo::from_bpm(117.0));
    rig.play(200);
    launch_at_once(rig, 1);
    rig.play(1);
    launch_at_once(rig, 0);
    launch_at_once(rig, 1);
    rig.play(150);
    rig.transport.set_tempo(Tempo::from_bpm(71.0));
    rig.play(150, [&](Tick now) { rig.player.stop(now, 0); });
    rig.play(slow_bar_blocks, [&](Tick now) { rig.launch(0, now); });
    rig.play(900);
}

} // namespace

TEST_CASE("What a stretched clip's next block needs is left for the time before it",
          "[engine][PERF-1]")
{
    Rig rig;
    rig.after_block = do_steps;
    launch_at_once(rig);
    rig.play(3 * slow_bar_blocks); // round its loop more than once
    // Its blocks take no step themselves, and leave no more than one.
    CHECK(std::all_of(rig.stepped.begin() + 1, rig.stepped.end(), [](int n) { return n == 0; }));
    CHECK(*std::ranges::max_element(rig.left_over) == 1);
    // About every other block needs one: none is done that is not used.
    const int left = std::accumulate(rig.left_over.begin(), rig.left_over.end(), 0);
    const auto blocks = static_cast<double>(rig.left_over.size());
    CHECK(left > 0.4 * blocks);
    CHECK(left < 0.7 * blocks);
}

TEST_CASE("A step that nobody did in time is done in the block", "[engine][PERF-1]")
{
    Rig rig;
    launch_at_once(rig);
    rig.play(400);
    CHECK(std::all_of(rig.stepped.begin() + 1, rig.stepped.end(), [](int n) { return n <= 1; }));
    CHECK(std::accumulate(rig.stepped.begin() + 1, rig.stepped.end(), 0) > 100);
}

TEST_CASE("A launch that waits leaves its steps too", "[engine][PERF-1][AUD-34]")
{
    Rig rig;
    rig.after_block = do_steps;
    rig.play(slow_bar_blocks, [&](Tick now) { rig.launch(0, now + 1); });
    rig.play(200);
    CHECK(rig.player.playing() == ClipId{1});
    CHECK(std::ranges::all_of(rig.stepped, [](int n) { return n == 0; }));
}

TEST_CASE("The sound is the same whoever does the steps, and whenever", "[engine][PERF-1][RT-3]")
{
    Rig in_the_block;
    play_session(in_the_block);

    Rig ahead;
    ahead.after_block = do_steps;
    play_session(ahead);
    CHECK(std::ranges::any_of(ahead.heard, [](float sample) { return sample != 0.0F; }));
    CHECK(ahead.heard == in_the_block.heard);

    // On a thread that is often still at it when the next block comes.
    Rig side_by_side;
    slow_step_us = 100;
    std::thread worker;
    side_by_side.after_block = [&](std::span<Stretcher* const> waiting) {
        if (worker.joinable()) {
            worker.join();
        }
        worker = std::thread([list = std::vector(waiting.begin(), waiting.end())] {
            do_steps(list);
        });
        std::this_thread::sleep_for(std::chrono::microseconds(30));
    };
    play_session(side_by_side);
    worker.join();
    CHECK(side_by_side.heard == in_the_block.heard);
}

TEST_CASE("A clip that stops leaves no step behind", "[engine][PERF-1]")
{
    Rig rig;
    for (int round = 0; round < 8; ++round) {
        launch_at_once(rig, static_cast<std::size_t>(round % 2));
        rig.play(static_cast<std::size_t>(3 + round));
    }
    rig.play(10, [&](Tick now) { rig.player.stop(now, 0); });
    CHECK(rig.player.idle());
    CHECK(rig.left_over.back() == 0);
    std::vector<Stretcher*> taken;
    while (Stretcher* const stretcher = rig.stretchers->take()) {
        CHECK_FALSE(stretcher->step_left());
        CHECK(stretcher->output_aside() == 0);
        taken.push_back(stretcher);
    }
    CHECK(taken.size() == StretcherPool::size);
    for (Stretcher* const stretcher : taken) {
        StretcherPool::give_back(stretcher);
    }
}

TEST_CASE("A change of tempo reaches a stretched clip a block later at most",
          "[engine][PERF-1][AUD-33]")
{
    // The clip's own tempo is 120 BPM. Steps come every second block or so, and
    // one may have been left already when the tempo changes.
    for (std::size_t moment = 0; moment < 6; ++moment) {
        Rig rig;
        rig.after_block = do_steps;
        launch_at_once(rig);
        rig.play(200 + moment);
        CHECK(last_ratio == Catch::Approx(1.2).epsilon(0.01));
        rig.transport.set_tempo(Tempo::from_bpm(80.0));
        std::size_t blocks = 0;
        while (last_ratio < 1.4 && blocks < 20) {
            rig.play(1);
            ++blocks;
        }
        INFO("changed after " << 200 + moment << " blocks");
        CHECK(blocks <= 3);
    }
}
