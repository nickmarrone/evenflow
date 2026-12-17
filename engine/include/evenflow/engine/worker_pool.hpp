// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The threads the render graph runs on (RT-3, ADR 0007): the audio thread and
// a pool of workers share the tasks of each block, such as one track each.
//
// A run, on the audio thread, publishes the job in one atomic word (which run
// it is, how many tasks, the next task to take), wakes as many sleeping
// workers as there are tasks beyond the first, and then takes tasks itself
// like any worker. Once no task is left to take, it waits only for the tasks
// workers have already taken, spinning on a counter: never on a lock or a
// system call (RT-1). A worker that wakes late finds nothing left and goes
// back to sleep, so a run never depends on a worker being woken in time.
//
// Between runs each worker sleeps on a counting wake-up of its own, the kind
// the audio thread already posts to the Sandbox (ADR 0014): posting it never
// blocks. A run wakes only workers the thread limit lets in.
//
// A system grants only so many threads the priority to run ahead of others. A worker
// without it can be put aside in the middle of a task, and then the audio thread waits.
// So as soon as at least half the workers wanted have the priority, the others take no
// tasks.
//
// No task outlives its run, so a render graph can be swapped or freed, and
// the engine stopped, between any two runs.
//
// The audio thread can also leave the workers tasks to do while it goes on
// (leave()), such as work the next block will need (ADR 0016). They are a job
// of their own beside the runs', and a worker takes a run's tasks before them.
// The audio thread never waits for one that has not begun: it takes them back.

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/realtime_priority.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace evenflow::engine {

// The render threads to use unless the user lowers it: one per core less one,
// left for the UI (RT-3, proposed); at least 1.
[[nodiscard]] std::size_t default_render_threads() noexcept;

class WorkerPool {
public:
    // A task of a run: `index` is from 0 to the run's count less one. It runs
    // on the audio thread or a worker, so it must be real-time safe (RT-1).
    using Task = void (*)(void* context, std::size_t index) noexcept;

    // Asks the system for priority for the thread that calls it; whether it got it.
    using AskPriority = bool (*)(std::chrono::nanoseconds block) noexcept;

    // The most threads a pool has, the calling thread included.
    static constexpr std::size_t max_threads = 256;

    // `threads` render, the thread that calls run() included, so `threads`
    // less one workers start (none for 1; 0 counts as 1, and more than
    // max_threads as max_threads). UI thread; starts threads. Where the
    // system cannot give the workers a wake-up (macOS before 14.4), the pool
    // has no workers and every task runs on the calling thread.
    explicit WorkerPool(std::size_t threads,
                        AskPriority ask_priority = &request_realtime_priority);
    // Stops and joins the workers, once they are done with what they were left
    // and have begun. No run() may be in progress.
    ~WorkerPool();
    WorkerPool(const WorkerPool&) = delete;
    WorkerPool& operator=(const WorkerPool&) = delete;
    WorkerPool(WorkerPool&&) = delete;
    WorkerPool& operator=(WorkerPool&&) = delete;

    // The threads it has, the calling thread included.
    [[nodiscard]] std::size_t threads() const noexcept { return workers_.size() + 1; }
    // Uses at most `threads` of them (at least 1) from the next run on, the
    // others sleeping. Any thread but the audio thread.
    void limit(std::size_t threads) noexcept;
    // Has the workers ask the system to run them ahead of ordinary threads
    // (request_realtime_priority()), so that nothing else on the machine makes a
    // block late; `block` is how long a block lasts. Each asks by itself when it
    // is next free. A caller that keeps a device's time asks for its own thread.
    // Once all have their answer, those refused take no more tasks if at least half of
    // the workers the limit lets in can be ones that were granted it.
    void make_realtime(std::chrono::nanoseconds block) noexcept;
    // The threads runs use now.
    [[nodiscard]] std::size_t active_threads() const noexcept
    {
        return active_.load(std::memory_order_relaxed);
    }

    // Audio thread: runs `task(context, index)` for each index below `count`,
    // on this thread and the workers, and returns once every one is done.
    // Tasks run in no particular order, possibly at the same time; each once.
    void run(std::size_t count, Task task, void* context) noexcept EVENFLOW_REALTIME
    {
        run(count, task, context, {});
    }

    // The same, with `body(index)` for each index; `body` is any callable
    // object, real-time safe and noexcept.
    template <typename Body>
    void run(std::size_t count, Body& body) noexcept EVENFLOW_REALTIME
    {
        run(count, &call<Body>, &body, {});
    }

    // The same, and calls `waits()` on this thread when it finds no task left to
    // take, before it waits for those that the workers took.
    template <typename Body, typename Waits>
    void run(std::size_t count, Body& body, Waits& waits) noexcept EVENFLOW_REALTIME
    {
        run(count, &call<Body>, &body,
            {.call = [](void* context) noexcept { (*static_cast<Waits*>(context))(); },
             .context = &waits});
    }

    // Audio thread: leaves the workers `body(index)` for each index below
    // `count` and returns at once; this thread does none of them. A task may
    // never be begun: with no workers, or where there is no time before
    // take_back(), and nothing beyond the first 65535 is. `body` must stay valid
    // until wait_for_left(). What was left before is taken back and waited for.
    template <typename Body>
    void leave(std::size_t count, Body& body) noexcept EVENFLOW_REALTIME
    {
        leave(count, &call<Body>, &body);
    }
    // Audio thread: has the workers begin none of the tasks that were left and that
    // they have not begun, and returns at once.
    void take_back() noexcept EVENFLOW_REALTIME;
    // Audio thread: takes back what was left, and returns once the workers are done
    // with what they had begun. Then none of them touches anything that was left.
    // Also from the thread that prepares or stops the engine, while no block runs.
    void wait_for_left() noexcept EVENFLOW_REALTIME;

private:
    // Told when the calling thread is out of tasks; `call` may be null.
    struct Waiting {
        void (*call)(void* context) noexcept = nullptr;
        void* context = nullptr;
    };

    template <typename Body>
    static void call(void* context, std::size_t index) noexcept
    {
        (*static_cast<Body*>(context))(index);
    }

    struct Job {
        Task task = nullptr;
        void* context = nullptr;
        std::size_t offset = 0; // the first index of the part being run
    };

    // At most this many tasks are in one published job; a longer run is
    // published in parts.
    static constexpr std::size_t job_capacity = 0xffff;

    // A job as the workers see it: its tasks are taken one by one through one
    // atomic word.
    struct Offer {
        // (number of the job << 32) | (count << 16) | next task. Only the audio
        // thread publishes a job; anyone takes a task by moving `next` on.
        alignas(64) std::atomic<std::uint64_t> claim{0};
        // Tasks of the job published that are done.
        alignas(64) std::atomic<std::uint32_t> done{0};
        // Written by the audio thread before it publishes, read only by whoever
        // took a task of that job; never rewritten while one is being run.
        Job job;
        std::uint32_t jobs = 0; // audio thread

        // Publishes `next_job`. Every task taken of the last one must be done.
        void publish(const Job& next_job, std::size_t count) noexcept EVENFLOW_REALTIME;
        // Takes the next task, if any is left, and runs it.
        bool take_one() noexcept EVENFLOW_REALTIME;
        // Lets no more tasks be taken. Returns how many were.
        std::size_t close() noexcept EVENFLOW_REALTIME;
        // Whether there is a task nobody has taken.
        [[nodiscard]] bool work_left() const noexcept;
        // Waits, without a system call, until `count` tasks are done.
        void wait_for(std::size_t count) const noexcept EVENFLOW_REALTIME;
    };

    void run(std::size_t count, Task task, void* context, Waiting waiting) noexcept
        EVENFLOW_REALTIME;
    void leave(std::size_t count, Task task, void* context) noexcept EVENFLOW_REALTIME;
    void run_part(std::size_t offset, std::size_t count, Task task, void* context,
                  Waiting waiting) noexcept EVENFLOW_REALTIME;
    // Decides which workers take tasks. `choosing_` is held.
    void choose_workers() noexcept;
    // Wakes those that sleep of the first `helpers` workers that take tasks.
    void wake(std::size_t helpers) noexcept EVENFLOW_REALTIME;
    // A worker's life: `index` is its place among the workers, from 0.
    void work(std::size_t index) noexcept;

    Offer run_;  // the run in progress
    Offer left_; // what the workers were left with
    alignas(64) std::atomic<std::size_t> active_{1};
    std::atomic<bool> stopping_{false};
    // How long a block lasts, for the priority asked for; 0 for none.
    std::atomic<std::chrono::nanoseconds::rep> realtime_block_{0};
    // A worker's wake-up, and whether it is asleep (or about to be) on it.
    struct Sleeper {
        ipc::SignalStorage storage{};
        ipc::CrossProcessSignal wake;
        std::atomic<bool> sleeping{false};
        std::atomic<bool> takes_tasks{true};
        // What it was told when it asked for priority. Guarded by `choosing_`.
        enum class Answer : std::uint8_t { none, granted, refused };
        Answer answer = Answer::none;
    };
    AskPriority ask_priority_;
    std::mutex choosing_;  // never taken by the audio thread, nor by a worker at a task
    std::size_t limit_ = 1; // guarded by `choosing_`
    std::unique_ptr<Sleeper[]> sleepers_; // one per worker
    std::vector<std::thread> workers_; // last: everything above exists before they start
};

} // namespace evenflow::engine
