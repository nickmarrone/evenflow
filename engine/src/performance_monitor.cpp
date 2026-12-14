// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/performance_monitor.hpp>

#include <algorithm>
#include <chrono>

namespace evenflow::engine {

namespace {

// How long the CPU load takes to settle on a new level.
constexpr double smoothing_seconds = 0.5;

std::int64_t steady_now(void*) noexcept
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

} // namespace

PerformanceMonitor::Clock PerformanceMonitor::steady_clock() noexcept
{
    return {&steady_now, nullptr};
}

void PerformanceMonitor::prepare(double sample_rate) noexcept
{
    sample_rate_ = sample_rate > 0.0 ? sample_rate : 48000.0;
    smoothed_ = 0.0;
    smoothed_ahead_ = 0.0;
    load_.store(0.0, std::memory_order_relaxed);
    load_ahead_.store(0.0, std::memory_order_relaxed);
    ahead_begin_ = 0;
    ahead_ns_ = 0;
    ahead_end_.store(0, std::memory_order_relaxed);
    slowest_share_ = 0.0;
    publish_slowest({});
}

std::int64_t PerformanceMonitor::begin_block() noexcept EVENFLOW_REALTIME
{
    phases_.fill(0);
    ahead_ns_ = 0;
    phase_begin_ = clock_.now(clock_.context);
    block_begin_ = phase_begin_;
    return phase_begin_;
}

void PerformanceMonitor::end_phase(BlockPhase phase) noexcept EVENFLOW_REALTIME
{
    const std::int64_t now = clock_.now(clock_.context);
    phases_[static_cast<std::size_t>(phase)] += now - phase_begin_;
    phase_begin_ = now;
}

void PerformanceMonitor::begin_ahead() noexcept EVENFLOW_REALTIME
{
    // What was done ahead of this block, until it began: from then on it is the
    // block that takes the time.
    const std::int64_t end = ahead_end_.load(std::memory_order_relaxed);
    ahead_ns_ = std::max<std::int64_t>(0, std::min(end, block_begin_) - ahead_begin_);
    ahead_end_.store(0, std::memory_order_relaxed);
    ahead_begin_ = clock_.now(clock_.context);
}

void PerformanceMonitor::ended_ahead() noexcept EVENFLOW_REALTIME
{
    const std::int64_t now = clock_.now(clock_.context);
    std::int64_t last = ahead_end_.load(std::memory_order_relaxed);
    while (last < now
           && !ahead_end_.compare_exchange_weak(last, now, std::memory_order_relaxed)) {
    }
}

void PerformanceMonitor::end_block(std::int64_t begin, std::uint32_t frames) noexcept
    EVENFLOW_REALTIME
{
    end_phase(BlockPhase::rest);
    const std::int64_t used_ns = phase_begin_ - begin;
    const double available = static_cast<double>(frames) / sample_rate_;
    if (available <= 0.0) {
        return;
    }
    const double used = static_cast<double>(used_ns) * 1e-9;
    if (used > available) {
        dropouts_.fetch_add(1, std::memory_order_relaxed);
    }
    const double alpha = std::min(1.0, available / smoothing_seconds);
    const double ahead = static_cast<double>(ahead_ns_) * 1e-9;
    smoothed_ += alpha * ((used + ahead) / available - smoothed_);
    smoothed_ahead_ += alpha * (ahead / available - smoothed_ahead_);
    load_.store(smoothed_, std::memory_order_relaxed);
    load_ahead_.store(smoothed_ahead_, std::memory_order_relaxed);
    if (used / available > slowest_share_) {
        slowest_share_ = used / available;
        BlockTiming block{.seconds = used, .available = available, .phases = {}};
        for (std::size_t n = 0; n < block_phase_count; ++n) {
            block.phases[n] = static_cast<double>(phases_[n]) * 1e-9;
        }
        publish_slowest(block);
    }
}

void PerformanceMonitor::publish_slowest(const BlockTiming& block) noexcept EVENFLOW_REALTIME
{
    // Each value is released after the odd version: a reader that gets one of them
    // sees that version too when it looks again.
    const std::uint32_t version = slowest_.version.load(std::memory_order_relaxed);
    slowest_.version.store(version + 1, std::memory_order_relaxed);
    slowest_.seconds.store(block.seconds, std::memory_order_release);
    slowest_.available.store(block.available, std::memory_order_release);
    for (std::size_t n = 0; n < block_phase_count; ++n) {
        slowest_.phases[n].store(block.phases[n], std::memory_order_release);
    }
    slowest_.version.store(version + 2, std::memory_order_release);
}

BlockTiming PerformanceMonitor::slowest_block() const noexcept
{
    for (;;) {
        const std::uint32_t version = slowest_.version.load(std::memory_order_acquire);
        BlockTiming block{.seconds = slowest_.seconds.load(std::memory_order_acquire),
                          .available = slowest_.available.load(std::memory_order_acquire),
                          .phases = {}};
        for (std::size_t n = 0; n < block_phase_count; ++n) {
            block.phases[n] = slowest_.phases[n].load(std::memory_order_acquire);
        }
        if (version % 2 == 0 && slowest_.version.load(std::memory_order_relaxed) == version) {
            return block;
        }
    }
}

} // namespace evenflow::engine
