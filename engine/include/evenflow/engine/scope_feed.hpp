// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the Scope is to show (TOOL-61 to TOOL-65), and the way it takes from the audio thread to
// the window. Engine::watch() says which signals; only while there are any does it cost anything.

#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/scope_settings.hpp>
#include <evenflow/engine/spsc_queue.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

// Some frames in a row, of all the traces.
struct ScopePart {
    std::uint64_t frame = 0; // the first, counted by the audio thread: a gap is one it left out
    std::uint32_t frames = 0;
    std::uint32_t number = 0; // of the signals asked for, as Engine::watch() returned it
    double sample_rate = 0.0;
    // Where the song is at the first of them, and how far it goes in each.
    double tick = 0.0;
    double ticks_per_frame = 0.0;
    bool playing = false;
    // In volts; empty where there is no such signal.
    std::array<std::vector<float>, scope_traces> volts{};
};

// The same as it goes from the one thread to the other, without its volts.
struct ScopeHead {
    std::uint32_t frames = 0;
    std::uint32_t number = 0;
    double sample_rate = 0.0;
    double tick = 0.0;
    double ticks_per_frame = 0.0;
    bool playing = false;
    std::array<bool, scope_traces> there{};
    std::uint64_t frame = 0; // these two are given to it
    std::uint64_t at = 0;
};

// From the one thread to the other, neither of which waits.
class ScopeFeed {
public:
    // More than a second at 48 kHz: the window has that long to come for it.
    static constexpr std::size_t capacity = std::size_t{1} << 16U;

    ScopeFeed();

    // Audio thread: a part begins, then its traces come, and then it goes. Without room for it,
    // begin() returns false and it is left out.
    [[nodiscard]] bool begin(const ScopeHead& head) noexcept EVENFLOW_REALTIME;
    void write(std::size_t trace, std::span<const double> volts) noexcept EVENFLOW_REALTIME;
    void send() noexcept EVENFLOW_REALTIME;

    // The window: the oldest part it has not had, or false.
    [[nodiscard]] bool read(ScopePart& into);

private:
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

    std::array<std::vector<float>, scope_traces> samples_{}; // rings
    SpscQueue<ScopeHead, 4096> heads_{};
    ScopeHead head_{};
    std::uint64_t frames_ = 0;  // so many went by
    std::uint64_t written_ = 0; // and so many went in
    std::atomic<std::uint64_t> read_{0};
};

} // namespace evenflow::engine
