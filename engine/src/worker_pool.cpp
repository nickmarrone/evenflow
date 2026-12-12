// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/worker_pool.hpp>

#include <algorithm>
#include <chrono>
#include <string>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86) || defined(_M_ARM64))
#include <intrin.h>
#endif

namespace evenflow::engine {

namespace {

constexpr std::uint64_t field_mask = 0xffff;

constexpr std::uint64_t pack(std::uint32_t run, std::size_t count, std::size_t next) noexcept
{
    return (std::uint64_t{run} << 32U) | (static_cast<std::uint64_t>(count) << 16U)
           | static_cast<std::uint64_t>(next);
}

// Tells the processor this thread is spinning, so a sibling hyperthread gets
// the core meanwhile. A hint only.
inline void spin_pause() noexcept EVENFLOW_REALTIME
{
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    _mm_pause();
#elif defined(_MSC_VER) && defined(_M_ARM64)
    __yield();
#elif defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
    __asm__ __volatile__("yield");
#endif
}

// How long a sleeping worker waits before it looks at the stop flag again.
constexpr auto idle_wait = std::chrono::milliseconds(100);

std::string wake_name(const void* pool)
{
    // Only Windows uses the name; it must be unique in the session.
    return "Local\\evenflow-workers-" + std::to_string(ipc::current_process_id()) + "-"
           + std::to_string(reinterpret_cast<std::uintptr_t>(pool));
}

} // namespace

std::size_t default_render_threads() noexcept
{
    const unsigned cores = std::thread::hardware_concurrency();
    return cores > 1 ? std::size_t{cores} - 1 : 1;
}

WorkerPool::WorkerPool(std::size_t threads)
{
    const std::size_t wanted = std::clamp<std::size_t>(threads, 1, max_threads);
    if (wanted == 1) {
        return;
    }
    try {
        wake_ = ipc::CrossProcessSignal::create(wake_storage_, wake_name(this));
    } catch (const ipc::IpcError&) {
        return; // no wake-up for workers: everything runs on the calling thread
    }
    workers_.reserve(wanted - 1);
    for (std::size_t n = 0; n + 1 < wanted; ++n) {
        workers_.emplace_back([this, n] { work(n); });
    }
    active_.store(wanted, std::memory_order_relaxed);
}

WorkerPool::~WorkerPool()
{
    stopping_.store(true, std::memory_order_release);
    for (std::size_t n = 0; n < workers_.size(); ++n) {
        wake_.post();
    }
    for (std::thread& worker : workers_) {
        worker.join();
    }
}

void WorkerPool::limit(std::size_t threads) noexcept
{
    active_.store(std::clamp<std::size_t>(threads, 1, workers_.size() + 1),
                  std::memory_order_relaxed);
}

void WorkerPool::run(std::size_t count, Task task, void* context) noexcept EVENFLOW_REALTIME
{
    for (std::size_t offset = 0; offset < count; offset += job_capacity) {
        run_part(offset, std::min(job_capacity, count - offset), task, context);
    }
}

void WorkerPool::run_part(std::size_t offset, std::size_t count, Task task, void* context) noexcept
    EVENFLOW_REALTIME
{
    const std::size_t helpers =
        std::min(active_.load(std::memory_order_relaxed) - 1, count - 1);
    if (helpers == 0) {
        for (std::size_t n = 0; n < count; ++n) {
            task(context, offset + n);
        }
        return;
    }
    // Every task of the last job is done (that run waited for them), so
    // nobody reads job_ now: a task is taken only through claim_, and it
    // offers none until the store below.
    job_ = Job{.task = task, .context = context, .offset = offset};
    done_.store(0, std::memory_order_relaxed);
    claim_.store(pack(++runs_, count, 0), std::memory_order_seq_cst);
    // Only workers that sleep need waking; one awake finds the job by itself
    // (see work()).
    const std::size_t wake = std::min(helpers, sleeping_.load(std::memory_order_seq_cst));
    for (std::size_t n = 0; n < wake; ++n) {
        wake_.post();
    }
    while (take_one()) {
    }
    // What is left is being run by workers that took it: wait for them,
    // without a system call.
    while (done_.load(std::memory_order_acquire) != count) {
        spin_pause();
    }
}

bool WorkerPool::take_one() noexcept EVENFLOW_REALTIME
{
    std::uint64_t state = claim_.load(std::memory_order_acquire);
    std::uint64_t next = 0;
    for (;;) {
        next = state & field_mask;
        const std::uint64_t count = (state >> 16U) & field_mask;
        if (next >= count) {
            return false;
        }
        // Succeeds only if the job is still the one read, with this task
        // still free: then job_ holds its task, and keeps it until done_
        // counts it.
        if (claim_.compare_exchange_weak(state, state + 1, std::memory_order_acq_rel,
                                         std::memory_order_acquire)) {
            break;
        }
    }
    const Job& job = job_;
    job.task(job.context, job.offset + static_cast<std::size_t>(next));
    done_.fetch_add(1, std::memory_order_release);
    return true;
}

bool WorkerPool::work_left() const noexcept
{
    const std::uint64_t state = claim_.load(std::memory_order_seq_cst);
    return (state & field_mask) < ((state >> 16U) & field_mask);
}

void WorkerPool::work(std::size_t index) noexcept
{
    for (;;) {
        if (stopping_.load(std::memory_order_acquire)) {
            return;
        }
        // Worker `index` is render thread index + 1; beyond the limit it
        // stays out.
        const bool taking = index + 1 < active_.load(std::memory_order_relaxed);
        if (taking) {
            while (take_one()) {
            }
        }
        // Counted as sleeping before it looks for a job one last time, and
        // run_part() publishes a job before it counts the sleepers: so either
        // this sees the job or the run wakes it (both seq_cst).
        sleeping_.fetch_add(1, std::memory_order_seq_cst);
        if (!taking || !work_left()) {
            (void)wake_.wait_for(idle_wait);
        }
        sleeping_.fetch_sub(1, std::memory_order_seq_cst);
    }
}

} // namespace evenflow::engine
