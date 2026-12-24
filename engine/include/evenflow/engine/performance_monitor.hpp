// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// What the audio thread spends a block on.
enum class BlockPhase : std::uint8_t {
    modulation, // the Modulators, and every value they move
    tracks,     // its own share of the tracks
    threads,    // waiting for the other render threads to finish theirs
    plugins,    // handing the Sandboxes their blocks, and waiting for them
    main,       // Main's inputs and its effects
    rest,       // all else: commands, the Transport, the metronome, the outputs
};
inline constexpr std::size_t block_phase_count = 6;

// How long a block took, in seconds.
struct BlockTiming {
    double seconds = 0.0;
    double available = 0.0; // how long its frames last
    std::array<double, block_phase_count> phases{};

    [[nodiscard]] double in(BlockPhase phase) const noexcept
    {
        return phases[static_cast<std::size_t>(phase)];
    }
};

// Times audio blocks against their deadlines (RT-4). The audio thread brackets
// each block with begin_block() and end_block(); a block that took longer than
// the time its frames last is a dropout, and the CPU load is the share of
// that time used, smoothed over about half a second. A device that detects
// xruns itself reports them with report_xrun(). In between, end_phase() says what
// the time went on, and the slowest block is kept with that. Work for the next
// block that other threads do after a block (ADR 0016) counts in the load, so that
// this still says how much room is left, but makes no dropout. Results are atomics,
// read from any thread. Nothing here ever stops or mutes the engine.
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
    // What passed since the last call, or since the block began, was `phase`. What is
    // left at the end of the block is the rest.
    void end_phase(BlockPhase phase) noexcept EVENFLOW_REALTIME;
    // In a block, once what could be done ahead of the next is known, and everything
    // left by the block before is done: what is done from now on is for the next.
    void begin_ahead() noexcept EVENFLOW_REALTIME;
    void end_block(std::int64_t begin, std::uint32_t frames) noexcept EVENFLOW_REALTIME;

    // Any thread, real-time safe: a piece of the work ahead is done.
    void ended_ahead() noexcept EVENFLOW_REALTIME;

    // Any thread, real-time safe: the device saw a buffer it missed.
    void report_xrun() noexcept EVENFLOW_REALTIME
    {
        dropouts_.fetch_add(1, std::memory_order_relaxed);
        xruns_.fetch_add(1, std::memory_order_release);
    }

    // Only those: what came in meanwhile may be lost, unlike when a block overran (REC-32).
    [[nodiscard]] std::uint64_t xruns() const noexcept
    {
        return xruns_.load(std::memory_order_acquire);
    }

    // Blocks that overran, plus xruns the device reported, since construction.
    [[nodiscard]] std::uint64_t dropouts() const noexcept
    {
        return dropouts_.load(std::memory_order_relaxed);
    }

    // Time used over time available, smoothed; 1.0 is a block that just made
    // its deadline. 0 before any block.
    [[nodiscard]] double cpu_load() const noexcept { return load_.load(std::memory_order_relaxed); }
    // The part of that which is work done ahead between the blocks, also over the
    // time available.
    [[nodiscard]] double load_ahead() const noexcept
    {
        return load_ahead_.load(std::memory_order_relaxed);
    }

    // The slowest block since prepare(), against the time it had.
    [[nodiscard]] BlockTiming slowest_block() const noexcept;

private:
    void publish_slowest(const BlockTiming& block) noexcept EVENFLOW_REALTIME;

    Clock clock_;
    double sample_rate_ = 48000.0;
    // Audio thread only.
    double smoothed_ = 0.0;
    double smoothed_ahead_ = 0.0;
    std::int64_t block_begin_ = 0;
    std::int64_t ahead_begin_ = 0; // when the work ahead of the next block began
    std::int64_t ahead_ns_ = 0;    // how long that ahead of this block took
    std::int64_t phase_begin_ = 0;
    std::array<std::int64_t, block_phase_count> phases_{}; // of this block, in nanoseconds
    double slowest_share_ = 0.0;

    // The slowest block. The version is odd while it is being written, so that a
    // reader can tell that it has a whole one.
    struct Slowest {
        std::atomic<std::uint32_t> version{0};
        std::atomic<double> seconds{0.0};
        std::atomic<double> available{0.0};
        std::array<std::atomic<double>, block_phase_count> phases{};
    };
    Slowest slowest_;
    std::atomic<std::uint64_t> dropouts_{0};
    std::atomic<std::uint64_t> xruns_{0};
    std::atomic<double> load_{0.0};
    std::atomic<double> load_ahead_{0.0};
    std::atomic<std::int64_t> ahead_end_{0}; // when the last piece of work ahead was done
};

} // namespace evenflow::engine
