// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>

#include <atomic>
#include <cstdint>

namespace evenflow::engine {

// Times audio blocks against their deadlines (RT-4). The audio thread brackets
// each block with begin_block() and end_block(); a block that took longer than
// the time its frames last is a dropout, and the CPU load is the share of
// that time used, smoothed over about half a second. A device that detects
// xruns itself reports them with report_xrun(). Results are atomics, read from
// any thread. Nothing here ever stops or mutes the engine.
class PerformanceMonitor {
public:
    // Where the time comes from: nanoseconds from any steady origin. Replace it
    // in tests to stall a block deterministically. `now` must be real-time safe.
    struct Clock {
        std::int64_t (*now)(void* context) noexcept = nullptr;
        void* context = nullptr;
    };

    // The steady clock (the default).
    static Clock steady_clock() noexcept;

    PerformanceMonitor() : clock_(steady_clock()) {}
    explicit PerformanceMonitor(Clock clock) : clock_(clock.now != nullptr ? clock : steady_clock())
    {
    }

    // Off the audio thread, before blocks start.
    void prepare(double sample_rate) noexcept;

    // Audio thread.
    [[nodiscard]] std::int64_t begin_block() noexcept EVENFLOW_REALTIME;
    void end_block(std::int64_t begin, std::uint32_t frames) noexcept EVENFLOW_REALTIME;

    // Any thread, real-time safe: the device saw a buffer it missed.
    void report_xrun() noexcept EVENFLOW_REALTIME
    {
        dropouts_.fetch_add(1, std::memory_order_relaxed);
    }

    // Blocks that overran, plus xruns the device reported, since construction.
    [[nodiscard]] std::uint64_t dropouts() const noexcept
    {
        return dropouts_.load(std::memory_order_relaxed);
    }

    // Time used over time available, smoothed; 1.0 is a block that just made
    // its deadline. 0 before any block.
    [[nodiscard]] double cpu_load() const noexcept { return load_.load(std::memory_order_relaxed); }

private:
    Clock clock_;
    double sample_rate_ = 48000.0;
    double smoothed_ = 0.0; // audio thread only
    std::atomic<std::uint64_t> dropouts_{0};
    std::atomic<double> load_{0.0};
};

} // namespace evenflow::engine
