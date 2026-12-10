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
    load_.store(0.0, std::memory_order_relaxed);
}

std::int64_t PerformanceMonitor::begin_block() noexcept EVENFLOW_REALTIME
{
    return clock_.now(clock_.context);
}

void PerformanceMonitor::end_block(std::int64_t begin, std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    const std::int64_t used_ns = clock_.now(clock_.context) - begin;
    const double available = static_cast<double>(frames) / sample_rate_;
    if (available <= 0.0) {
        return;
    }
    const double used = static_cast<double>(used_ns) * 1e-9;
    if (used > available) {
        dropouts_.fetch_add(1, std::memory_order_relaxed);
    }
    const double alpha = std::min(1.0, available / smoothing_seconds);
    smoothed_ += alpha * (used / available - smoothed_);
    load_.store(smoothed_, std::memory_order_relaxed);
}

} // namespace evenflow::engine
