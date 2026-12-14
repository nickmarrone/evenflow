// SPDX-License-Identifier: AGPL-3.0-or-later

// The worker pool the render graph runs on (RT-3): every task of a run is
// done once, on the calling thread and the workers together, and the run
// returns only when all are done.

#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <thread>
#include <vector>

using evenflow::engine::default_render_threads;
using evenflow::engine::WorkerPool;

namespace {

using Clock = std::chrono::steady_clock;

// Tasks that each wait, for a few seconds at most, until `wanted` tasks have
// started at once: only threads working side by side get there.
struct Meeting {
    std::size_t wanted = 0;
    std::atomic<std::size_t> started{0};
    std::atomic<std::size_t> met{0};
    // Which thread ran each task, by its order of arrival.
    std::array<std::thread::id, 64> threads{};
    std::atomic<std::size_t> arrived{0};

    void operator()(std::size_t /*index*/) noexcept EVENFLOW_REALTIME
    {
        const std::size_t order = arrived.fetch_add(1);
        if (order < threads.size()) {
            threads[order] = std::this_thread::get_id();
        }
        started.fetch_add(1);
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        while (started.load() < wanted && Clock::now() < deadline) {
        }
        if (started.load() >= wanted) {
            met.fetch_add(1);
        }
    }

    [[nodiscard]] std::size_t distinct_threads() const
    {
        std::vector<std::thread::id> seen(threads.begin(),
                                          threads.begin()
                                              + static_cast<std::ptrdiff_t>(std::min(
                                                  arrived.load(), threads.size())));
        std::sort(seen.begin(), seen.end());
        return static_cast<std::size_t>(std::unique(seen.begin(), seen.end()) - seen.begin());
    }
};

} // namespace

TEST_CASE("The default is one render thread per core less one", "[engine][RT-3]")
{
    const unsigned cores = std::thread::hardware_concurrency();
    const std::size_t expected = cores > 1 ? cores - 1 : 1;
    CHECK(default_render_threads() == expected);
}

TEST_CASE("A run does every task once and returns when all are done", "[engine][RT-3]")
{
    WorkerPool pool(4);
    CHECK(pool.threads() == 4);
    constexpr std::size_t tasks = 300;
    std::vector<std::atomic<int>> runs(tasks);
    auto count = [&](std::size_t index) noexcept EVENFLOW_REALTIME { runs[index].fetch_add(1); };
    for (int round = 1; round <= 200; ++round) {
        pool.run(tasks, count);
        // Every task of this run is over before run() returns.
        REQUIRE(std::all_of(runs.begin(), runs.end(),
                            [round](const std::atomic<int>& n) { return n.load() == round; }));
    }
}

TEST_CASE("A run of no tasks, or of one, returns at once", "[engine][RT-3]")
{
    WorkerPool pool(3);
    int calls = 0;
    auto task = [&](std::size_t) noexcept EVENFLOW_REALTIME { ++calls; };
    pool.run(0, task);
    CHECK(calls == 0);
    pool.run(1, task);
    CHECK(calls == 1);
}

TEST_CASE("The workers run tasks side by side with the calling thread", "[engine][RT-3]")
{
    WorkerPool pool(4);
    Meeting meeting;
    meeting.wanted = 4;
    pool.run(4, meeting);
    CHECK(meeting.met.load() == 4);
    CHECK(meeting.distinct_threads() == 4);
}

TEST_CASE("A pool of one thread runs every task on the calling thread", "[engine][RT-3]")
{
    WorkerPool pool(1);
    CHECK(pool.threads() == 1);
    std::vector<std::thread::id> ran(50);
    auto record = [&](std::size_t index) noexcept EVENFLOW_REALTIME {
        ran[index] = std::this_thread::get_id();
    };
    pool.run(ran.size(), record);
    CHECK(std::all_of(ran.begin(), ran.end(),
                      [](std::thread::id id) { return id == std::this_thread::get_id(); }));
}

TEST_CASE("Lowering the thread count leaves the other workers out", "[engine][RT-3]")
{
    WorkerPool pool(6);
    pool.limit(2);
    CHECK(pool.active_threads() == 2);
    for (int round = 0; round < 20; ++round) {
        Meeting meeting;
        meeting.wanted = 2;
        pool.run(8, meeting);
        CHECK(meeting.distinct_threads() <= 2);
    }
    // Back up again, as far as the pool goes.
    pool.limit(10);
    CHECK(pool.active_threads() == 6);
    Meeting meeting;
    meeting.wanted = 6;
    pool.run(6, meeting);
    CHECK(meeting.met.load() == 6);
}

TEST_CASE("A pool stops promptly, idle or right after a run", "[engine][RT-3]")
{
    const auto begin = Clock::now();
    {
        WorkerPool idle(8);
    }
    {
        WorkerPool busy(8);
        std::atomic<int> sum{0};
        auto add = [&](std::size_t index) noexcept EVENFLOW_REALTIME {
            sum.fetch_add(static_cast<int>(index));
        };
        busy.run(100, add);
        CHECK(sum.load() == 4950);
    }
    CHECK(Clock::now() - begin < std::chrono::seconds(2));
}

TEST_CASE("The workers do what they are left with while the calling thread goes on",
          "[engine][RT-3][PERF-1]")
{
    WorkerPool pool(4);
    constexpr std::size_t tasks = 40;
    std::vector<std::atomic<int>> done(tasks);
    std::atomic<int> here{0};
    const std::thread::id caller = std::this_thread::get_id();
    auto task = [&](std::size_t index) noexcept EVENFLOW_REALTIME {
        if (std::this_thread::get_id() == caller) {
            here.fetch_add(1);
        }
        done[index].fetch_add(1);
    };
    const auto all_done = [&] {
        return std::ranges::all_of(done, [](const std::atomic<int>& n) { return n.load() == 1; });
    };
    pool.leave(tasks, task);
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (!all_done() && Clock::now() < deadline) {
        std::this_thread::yield();
    }
    CHECK(all_done());
    CHECK(here.load() == 0);
    pool.wait_for_left();
}

TEST_CASE("Work taken back is not begun, and what was begun is waited for",
          "[engine][RT-3][PERF-1]")
{
    WorkerPool pool(3);
    for (int round = 0; round < 500; ++round) {
        constexpr std::size_t tasks = 64;
        std::atomic<int> begun{0};
        std::atomic<int> ended{0};
        auto task = [&](std::size_t) noexcept EVENFLOW_REALTIME {
            begun.fetch_add(1);
            for (int n = 0; n < 200; ++n) {
                (void)ended.load();
            }
            ended.fetch_add(1);
        };
        pool.leave(tasks, task);
        // A run in between is not held up by it, nor mixed up with it.
        std::atomic<int> ran{0};
        auto count = [&](std::size_t) noexcept EVENFLOW_REALTIME { ran.fetch_add(1); };
        pool.run(8, count);
        REQUIRE(ran.load() == 8);
        pool.wait_for_left();
        const int after = ended.load();
        REQUIRE(begun.load() == after);
        REQUIRE(after <= static_cast<int>(tasks));
        pool.run(8, count);
        REQUIRE(begun.load() == after);
    }
}

TEST_CASE("Taking work back does not wait for what was begun", "[engine][RT-3][PERF-1]")
{
    WorkerPool pool(2);
    std::atomic<bool> go_on{false};
    std::atomic<int> begun{0};
    auto slow = [&](std::size_t) noexcept EVENFLOW_REALTIME {
        begun.fetch_add(1);
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        while (!go_on.load() && Clock::now() < deadline) {
        }
    };
    pool.leave(8, slow);
    while (begun.load() == 0) {
        std::this_thread::yield();
    }
    pool.take_back();
    CHECK_FALSE(go_on.load()); // it is back while the worker is still at the first
    go_on.store(true);
    pool.wait_for_left();
    CHECK(begun.load() == 1); // and the others were never begun
}

TEST_CASE("A run has workers though others are still at what they were left",
          "[engine][RT-3][PERF-1]")
{
    WorkerPool pool(4);
    std::atomic<bool> go_on{false};
    std::atomic<int> begun{0};
    auto slow = [&](std::size_t) noexcept EVENFLOW_REALTIME {
        begun.fetch_add(1);
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        while (!go_on.load() && Clock::now() < deadline) {
        }
    };
    pool.leave(1, slow);
    while (begun.load() == 0) {
        std::this_thread::yield();
    }
    // Two tasks that meet: the second needs a worker, and one is busy.
    Meeting meeting;
    meeting.wanted = 2;
    pool.run(2, meeting);
    CHECK(meeting.met.load() == 2);
    CHECK_FALSE(go_on.load());
    go_on.store(true);
    pool.wait_for_left();
}

TEST_CASE("A pool of one thread begins nothing it is left with", "[engine][RT-3][PERF-1]")
{
    WorkerPool pool(1);
    int calls = 0;
    auto task = [&](std::size_t) noexcept EVENFLOW_REALTIME { ++calls; };
    pool.leave(5, task);
    pool.wait_for_left();
    CHECK(calls == 0);
}
