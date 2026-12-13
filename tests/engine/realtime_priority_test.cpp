// SPDX-License-Identifier: AGPL-3.0-or-later

// Real-time priority for the threads that render (RT-3). Whether the system
// grants it is up to the machine, so the tests check what follows from its
// answer.

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/realtime_priority.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <thread>

#if defined(__linux__)
#include <sched.h>
#endif

using evenflow::engine::request_realtime_priority;
using evenflow::engine::WorkerPool;
using namespace std::chrono_literals;

namespace {

constexpr auto block = 2'666'667ns; // 128 frames at 48 kHz

// Whether the calling thread runs ahead of ordinary ones.
bool runs_ahead() noexcept
{
#if defined(__linux__)
    const int policy = sched_getscheduler(0) & ~SCHED_RESET_ON_FORK;
    return policy == SCHED_RR || policy == SCHED_FIFO;
#else
    return true; // the systems without a way to look
#endif
}

// What a thread of its own is told when it asks.
bool granted_to_a_thread()
{
    bool granted = false;
    std::thread([&] { granted = request_realtime_priority(block); }).join();
    return granted;
}

} // namespace

TEST_CASE("A thread granted real-time priority has it", "[engine][RT-3]")
{
    bool granted = false;
    bool again = false;
    bool ahead = false;
    std::thread([&] {
        granted = request_realtime_priority(block);
        ahead = runs_ahead();
        again = request_realtime_priority(block);
    }).join();
    if (!granted) {
        SKIP("this system grants no real-time priority here");
    }
    CHECK(ahead);
    CHECK(again);
}

TEST_CASE("A pool's workers take real-time priority when asked to", "[engine][RT-3]")
{
    WorkerPool pool(3);
    const auto caller = std::this_thread::get_id();
    // Each task waits for the others, so that each runs on a thread of its own.
    const auto workers_ahead = [&] {
        std::atomic<int> met{0};
        std::atomic<int> ahead{0};
        auto task = [&](std::size_t) noexcept {
            ++met;
            while (met.load() < 3) {
            }
            if (std::this_thread::get_id() != caller && runs_ahead()) {
                ++ahead;
            }
        };
        pool.run(3, task);
        return ahead.load();
    };
#if defined(__linux__)
    CHECK(workers_ahead() == 0);
#endif
    pool.make_realtime(block);
    // They ask by themselves, each when it is next free, and runs go on.
    const bool granted = granted_to_a_thread();
    const auto end = std::chrono::steady_clock::now() + 5s;
    int ahead = workers_ahead();
    while (granted && ahead < 2 && std::chrono::steady_clock::now() < end) {
        std::this_thread::sleep_for(10ms);
        ahead = workers_ahead();
    }
    if (!granted) {
        SKIP("this system grants no real-time priority here");
    }
    CHECK(ahead == 2);
}

TEST_CASE("Workers with real-time priority outlast a long stretch without a pause",
          "[engine][RT-3][serial]")
{
    // Longer than a system that limits such threads allows one to run on.
    WorkerPool pool(2);
    pool.make_realtime(block);
    std::this_thread::sleep_for(300ms);
    std::atomic<int> done{0};
    auto task = [&](std::size_t) noexcept {
        const auto end = std::chrono::steady_clock::now() + 1ms;
        while (std::chrono::steady_clock::now() < end) {
        }
        ++done;
    };
    const auto end = std::chrono::steady_clock::now() + 600ms;
    int runs = 0;
    while (std::chrono::steady_clock::now() < end) {
        pool.run(2, task);
        ++runs;
    }
    CHECK(done.load() == 2 * runs);
}
