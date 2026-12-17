// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/worker_pool.hpp>

#include "spin_pause.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <utility>

namespace evenflow::engine {

namespace {

constexpr std::uint64_t field_mask = 0xffff;

constexpr std::uint64_t pack(std::uint32_t job, std::size_t count, std::size_t next) noexcept
{
    return (std::uint64_t{job} << 32U) | (static_cast<std::uint64_t>(count) << 16U)
           | static_cast<std::uint64_t>(next);
}

// How long a sleeping worker waits before it looks at the stop flag again.
constexpr auto idle_wait = std::chrono::milliseconds(100);

std::string wake_name(const void* pool, std::size_t worker)
{
    // Only Windows uses the name; it must be unique in the session.
    return "Local\\evenflow-worker-" + std::to_string(ipc::current_process_id()) + "-"
           + std::to_string(reinterpret_cast<std::uintptr_t>(pool)) + "-"
           + std::to_string(worker);
}

} // namespace

std::size_t default_render_threads() noexcept
{
    const unsigned cores = std::thread::hardware_concurrency();
    return cores > 1 ? std::size_t{cores} - 1 : 1;
}

WorkerPool::WorkerPool(std::size_t threads, AskPriority ask_priority)
    : ask_priority_(ask_priority)
{
    const std::size_t wanted = std::clamp<std::size_t>(threads, 1, max_threads);
    if (wanted == 1) {
        return;
    }
    auto sleepers = std::make_unique<Sleeper[]>(wanted - 1);
    try {
        for (std::size_t n = 0; n + 1 < wanted; ++n) {
            sleepers[n].wake =
                ipc::CrossProcessSignal::create(sleepers[n].storage, wake_name(this, n));
        }
    } catch (const ipc::IpcError&) {
        return; // no wake-up for workers: everything runs on the calling thread
    }
    sleepers_ = std::move(sleepers);
    limit_ = wanted;
    active_.store(wanted, std::memory_order_relaxed);
    workers_.reserve(wanted - 1);
    // A worker chooses among all of them as soon as it has its answer, so it waits
    // until they are all here.
    const std::scoped_lock lock(choosing_);
    for (std::size_t n = 0; n + 1 < wanted; ++n) {
        workers_.emplace_back([this, n] { work(n); });
    }
}

WorkerPool::~WorkerPool()
{
    wait_for_left();
    stopping_.store(true, std::memory_order_release);
    for (std::size_t n = 0; n < workers_.size(); ++n) {
        sleepers_[n].wake.post();
    }
    for (std::thread& worker : workers_) {
        worker.join();
    }
}

void WorkerPool::limit(std::size_t threads) noexcept
{
    const std::scoped_lock lock(choosing_);
    limit_ = std::clamp<std::size_t>(threads, 1, workers_.size() + 1);
    choose_workers();
}

void WorkerPool::choose_workers() noexcept
{
    const std::size_t wanted = limit_ - 1;
    std::size_t granted = 0;
    bool all_answered = true;
    for (std::size_t n = 0; n < workers_.size(); ++n) {
        granted += sleepers_[n].answer == Sleeper::Answer::granted ? 1U : 0U;
        all_answered = all_answered && sleepers_[n].answer != Sleeper::Answer::none;
    }
    const bool only_granted = all_answered && granted != 0 && 2 * granted >= wanted;
    std::size_t chosen = 0;
    for (std::size_t n = 0; n < workers_.size(); ++n) {
        const bool takes = chosen < wanted
                           && (!only_granted || sleepers_[n].answer == Sleeper::Answer::granted);
        sleepers_[n].takes_tasks.store(takes, std::memory_order_relaxed);
        chosen += takes ? 1U : 0U;
    }
    active_.store(chosen + 1, std::memory_order_relaxed);
}

void WorkerPool::make_realtime(std::chrono::nanoseconds block) noexcept
{
    realtime_block_.store(block.count(), std::memory_order_relaxed);
    for (std::size_t n = 0; n < workers_.size(); ++n) {
        sleepers_[n].wake.post();
    }
}

void WorkerPool::run(std::size_t count, Task task, void* context, Waiting waiting) noexcept
    EVENFLOW_REALTIME
{
    for (std::size_t offset = 0; offset < count; offset += job_capacity) {
        run_part(offset, std::min(job_capacity, count - offset), task, context, waiting);
    }
}

void WorkerPool::run_part(std::size_t offset, std::size_t count, Task task, void* context,
                          Waiting waiting) noexcept EVENFLOW_REALTIME
{
    const std::size_t helpers =
        std::min(active_.load(std::memory_order_relaxed) - 1, count - 1);
    if (helpers == 0) {
        for (std::size_t n = 0; n < count; ++n) {
            task(context, offset + n);
        }
        if (waiting.call != nullptr) {
            waiting.call(waiting.context);
        }
        return;
    }
    run_.publish(Job{.task = task, .context = context, .offset = offset}, count);
    wake(helpers);
    while (run_.take_one()) {
    }
    if (waiting.call != nullptr) {
        waiting.call(waiting.context);
    }
    // What is left is being run by workers that took it.
    run_.wait_for(count);
}

void WorkerPool::leave(std::size_t count, Task task, void* context) noexcept EVENFLOW_REALTIME
{
    wait_for_left();
    const std::size_t helpers = std::min(active_.load(std::memory_order_relaxed) - 1, count);
    if (helpers == 0) {
        return;
    }
    left_.publish(Job{.task = task, .context = context}, std::min(count, job_capacity));
    wake(helpers);
}

void WorkerPool::take_back() noexcept EVENFLOW_REALTIME
{
    (void)left_.close();
}

void WorkerPool::wait_for_left() noexcept EVENFLOW_REALTIME
{
    left_.wait_for(left_.close());
}

void WorkerPool::wake(std::size_t helpers) noexcept EVENFLOW_REALTIME
{
    // Only those asleep need waking; one awake finds the job by itself (see work()).
    for (std::size_t n = 0; n < workers_.size() && helpers != 0; ++n) {
        if (!sleepers_[n].takes_tasks.load(std::memory_order_relaxed)) {
            continue;
        }
        --helpers;
        if (sleepers_[n].sleeping.load(std::memory_order_seq_cst)) {
            sleepers_[n].wake.post();
        }
    }
}

void WorkerPool::Offer::publish(const Job& next_job, std::size_t count) noexcept EVENFLOW_REALTIME
{
    // Every task of the last job is done, so nobody reads `job` now: a task is
    // taken only through `claim`, and it offers none until the store below.
    job = next_job;
    done.store(0, std::memory_order_relaxed);
    claim.store(pack(++jobs, count, 0), std::memory_order_seq_cst);
}

bool WorkerPool::Offer::take_one() noexcept EVENFLOW_REALTIME
{
    std::uint64_t state = claim.load(std::memory_order_acquire);
    std::uint64_t next = 0;
    for (;;) {
        next = state & field_mask;
        const std::uint64_t count = (state >> 16U) & field_mask;
        if (next >= count) {
            return false;
        }
        // Succeeds only if the job is still the one read, with this task
        // still free: then `job` holds its task, and keeps it until `done`
        // counts it.
        if (claim.compare_exchange_weak(state, state + 1, std::memory_order_acq_rel,
                                        std::memory_order_acquire)) {
            break;
        }
    }
    job.task(job.context, job.offset + static_cast<std::size_t>(next));
    done.fetch_add(1, std::memory_order_release);
    return true;
}

std::size_t WorkerPool::Offer::close() noexcept EVENFLOW_REALTIME
{
    // The count becomes the tasks taken so far, so closing again says the same.
    std::uint64_t state = claim.load(std::memory_order_acquire);
    for (;;) {
        const std::uint64_t taken = state & field_mask;
        const std::uint64_t closed =
            pack(static_cast<std::uint32_t>(state >> 32U), taken, taken);
        if (state == closed
            || claim.compare_exchange_weak(state, closed, std::memory_order_acq_rel,
                                           std::memory_order_acquire)) {
            return static_cast<std::size_t>(taken);
        }
    }
}

bool WorkerPool::Offer::work_left() const noexcept
{
    const std::uint64_t state = claim.load(std::memory_order_seq_cst);
    return (state & field_mask) < ((state >> 16U) & field_mask);
}

void WorkerPool::Offer::wait_for(std::size_t count) const noexcept EVENFLOW_REALTIME
{
    while (done.load(std::memory_order_acquire) != count) {
        spin_pause();
    }
}

void WorkerPool::work(std::size_t index) noexcept
{
    using Clock = std::chrono::steady_clock;
    std::chrono::nanoseconds::rep realtime_block = 0;
    bool realtime = false;
    Clock::time_point rested = Clock::now();
    Sleeper& sleeper = sleepers_[index];
    for (;;) {
        if (stopping_.load(std::memory_order_acquire)) {
            return;
        }
        // Nothing waits for a worker that is not at a task, so it may take its
        // time over this.
        const auto wanted = realtime_block_.load(std::memory_order_relaxed);
        if (wanted != realtime_block) {
            realtime_block = wanted;
            realtime = ask_priority_(std::chrono::nanoseconds(wanted));
            const std::scoped_lock lock(choosing_);
            sleeper.answer = realtime ? Sleeper::Answer::granted : Sleeper::Answer::refused;
            choose_workers();
        }
        const bool taking = sleeper.takes_tasks.load(std::memory_order_relaxed);
        if (taking) {
            // A run has the audio thread waiting, so its tasks go first.
            while (run_.take_one() || left_.take_one()) {
            }
        }
        // Marked asleep before it looks for a job one last time, and a job is
        // published before wake() looks for sleepers: so either this sees the
        // job or wake() sees it asleep (both seq_cst).
        sleeper.sleeping.store(true, std::memory_order_seq_cst);
        const Clock::time_point idle = Clock::now();
        if (!taking || !(run_.work_left() || left_.work_left())) {
            (void)sleeper.wake.wait_for(idle_wait);
        }
        sleeper.sleeping.store(false, std::memory_order_seq_cst);
        // A thread with real-time priority may not run on and on. On an engine
        // that keeps up, the wait above is a real one in every block; on one that
        // does not, it returns at once, and this is the rest.
        if (const Clock::time_point now = Clock::now(); now - idle >= realtime_rest.rest) {
            rested = now;
        } else if (realtime && now - rested >= realtime_rest.after) {
            std::this_thread::sleep_for(realtime_rest.rest);
            rested = Clock::now();
        }
    }
}

} // namespace evenflow::engine
