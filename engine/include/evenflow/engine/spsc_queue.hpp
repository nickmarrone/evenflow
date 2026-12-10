// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <optional>
#include <type_traits>

namespace evenflow::engine {

// A fixed-size, lock-free queue between exactly one producer thread and one
// consumer thread, for handing small values to and from the audio thread
// (RT-1). Neither side allocates, locks or waits: try_push() fails when the
// queue is full and try_pop() returns nothing when it is empty.
//
// Holds up to Capacity values, which must be a power of two. T must be
// trivially copyable, so copying one in or out cannot allocate or throw.
template <typename T, std::size_t Capacity>
class SpscQueue {
    static_assert(Capacity > 0 && (Capacity & (Capacity - 1)) == 0,
                  "Capacity must be a power of two");
    static_assert(std::is_trivially_copyable_v<T> && std::is_default_constructible_v<T>);
    static_assert(std::atomic<std::size_t>::is_always_lock_free);

public:
    // Producer thread only. Returns false, leaving the queue unchanged, if it
    // is full.
    bool try_push(const T& value) noexcept
    {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail - head_.load(std::memory_order_acquire) == Capacity) {
            return false;
        }
        slots_[tail & mask] = value;
        tail_.store(tail + 1, std::memory_order_release);
        return true;
    }

    // Consumer thread only. The oldest value, or nothing if the queue is empty.
    std::optional<T> try_pop() noexcept
    {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire)) {
            return std::nullopt;
        }
        const T value = slots_[head & mask];
        head_.store(head + 1, std::memory_order_release);
        return value;
    }

private:
    static constexpr std::size_t mask = Capacity - 1;

    // The counters only grow (wrapping is harmless: the difference stays
    // right); each lives on its own cache line so the two threads do not
    // contend for one.
    alignas(64) std::atomic<std::size_t> head_{0}; // next slot to read
    alignas(64) std::atomic<std::size_t> tail_{0}; // next slot to write
    alignas(64) std::array<T, Capacity> slots_{};
};

} // namespace evenflow::engine
