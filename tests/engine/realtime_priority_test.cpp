// SPDX-License-Identifier: AGPL-3.0-or-later

// Real-time priority for the threads that render (RT-3). Whether the system
// grants it is up to the machine, so the tests check what follows from its
// answer.

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/realtime_priority.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <set>
#include <thread>

#if defined(__linux__)
#include <sched.h>
#endif

using evenflow::engine::request_plugin_priority;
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

TEST_CASE("The thread of a plugin that runs on loses its priority, and nothing else",
          "[engine][RT-3][PLG-11]")
{
    // Twice: the first time leaves the process as it was.
    for (int round = 0; round < 2; ++round) {
        bool granted = false;
        bool ahead = false;
        [[maybe_unused]] bool still_ahead = false;
        std::thread([&] {
            granted = request_plugin_priority(block);
            ahead = runs_ahead();
            // Longer than RealtimeKit has the kernel let a process live.
            for (const auto end = std::chrono::steady_clock::now() + 400ms;
                 granted && std::chrono::steady_clock::now() < end;) {
            }
            still_ahead = runs_ahead();
        }).join();
        if (!granted) {
            SKIP("this system grants no real-time priority here");
        }
        CHECK(ahead);
#if defined(__linux__)
        CHECK_FALSE(still_ahead);
#endif
    }
}

TEST_CASE("A pool's workers take real-time priority when asked to", "[engine][RT-3]")
{
    WorkerPool pool(3);
    const auto caller = std::this_thread::get_id();
    // Each task waits for the others, so that each runs on a thread of its own; but not for
    // ever, as a worker that is refused may take no more tasks. Where this thread is kept
    // waiting for longer, a worker takes two tasks, so what counts is the workers.
    const auto workers_ahead = [&] {
        std::atomic<int> met{0};
        std::array<std::thread::id, 3> ahead_on{}; // by task; none for one not ahead
        auto task = [&](std::size_t index) noexcept {
            ++met;
            const auto enough = std::chrono::steady_clock::now() + 100ms;
            while (met.load() < 3 && std::chrono::steady_clock::now() < enough) {
            }
            if (std::this_thread::get_id() != caller && runs_ahead()) {
                ahead_on[index] = std::this_thread::get_id();
            }
        };
        pool.run(ahead_on.size(), task);
        std::set<std::thread::id> workers(ahead_on.begin(), ahead_on.end());
        workers.erase(std::thread::id{});
        return workers.size();
    };
#if defined(__linux__)
    CHECK(workers_ahead() == 0);
#endif
    pool.make_realtime(block);
    // They ask by themselves, each when it is next free, and runs go on.
    const bool granted = granted_to_a_thread();
    const auto end = std::chrono::steady_clock::now() + 5s;
    std::size_t ahead = workers_ahead();
    while (granted && ahead < 2 && std::chrono::steady_clock::now() < end) {
        std::this_thread::sleep_for(10ms);
        ahead = workers_ahead();
    }
    if (!granted) {
        SKIP("this system grants no real-time priority here");
    }
    CHECK(ahead == 2);
}

namespace {

// A system that grants the priority to so many threads and refuses the rest.
std::atomic<int> grants_left{0};

bool ask_a_system_with_few(std::chrono::nanoseconds) noexcept
{
    return grants_left.fetch_sub(1) > 0;
}

// The threads a pool settles on, once its workers have asked.
std::size_t settles_on(const WorkerPool& pool, std::size_t threads)
{
    const auto end = std::chrono::steady_clock::now() + 5s;
    while (pool.active_threads() != threads && std::chrono::steady_clock::now() < end) {
        std::this_thread::sleep_for(1ms);
    }
    std::this_thread::sleep_for(20ms); // and it stays
    return pool.active_threads();
}

} // namespace

TEST_CASE("Workers refused real-time priority leave the tasks to those that have it",
          "[engine][RT-3][PERF-1]")
{
    grants_left = 4;
    WorkerPool pool(8, &ask_a_system_with_few);
    CHECK(pool.active_threads() == 8);
    pool.make_realtime(block);
    CHECK(settles_on(pool, 5) == 5);
    CHECK(grants_left.load() == -3);

    // Every task is still done, by no more threads than that.
    std::array<std::atomic<int>, 64> done{};
    std::array<std::thread::id, 64> done_by{};
    std::set<std::thread::id> threads;
    auto task = [&](std::size_t index) noexcept {
        ++done[index];
        done_by[index] = std::this_thread::get_id(); // a lock is not for a worker
    };
    for (int round = 1; round <= 50; ++round) {
        pool.run(done.size(), task);
        threads.insert(done_by.begin(), done_by.end());
        for (const auto& times : done) {
            REQUIRE(times.load() == round);
        }
    }
    CHECK(threads.size() <= 5);

    // A lower limit still takes those with the priority, and a higher one no others.
    pool.limit(3);
    CHECK(pool.active_threads() == 3);
    pool.limit(8);
    CHECK(pool.active_threads() == 5);
}

TEST_CASE("Where few workers have real-time priority, or none, all take tasks",
          "[engine][RT-3]")
{
    grants_left = GENERATE(0, 2);
    WorkerPool pool(8, &ask_a_system_with_few);
    const int refused = grants_left.load() - 7;
    pool.make_realtime(block);
    const auto end = std::chrono::steady_clock::now() + 5s;
    while (grants_left.load() != refused && std::chrono::steady_clock::now() < end) {
        std::this_thread::sleep_for(1ms);
    }
    CHECK(settles_on(pool, 8) == 8);
    // With a lower limit, the two are half of those wanted, or more.
    pool.limit(5);
    CHECK(pool.active_threads() == (refused == -7 ? 5U : 3U));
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
