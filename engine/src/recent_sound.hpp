// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The last few thousand frames of a sound, in mono, for a panel to analyse
// (PEQ-7): written by the audio thread without a lock or an allocation, read by
// the UI thread at any time. A read that the writer overtakes gets a few newer
// samples among the older ones, which a picture of the spectrum does not show.

#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

class RecentSound {
public:
    static constexpr std::size_t capacity = 8192;

    // Audio thread: the next `frames` frames, as the middle of the two sides.
    void write(const double* left, const double* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME
    {
        std::uint64_t at = written_.load(std::memory_order_relaxed);
        for (std::size_t n = 0; n < frames; ++n, ++at) {
            samples_[at % capacity].store(static_cast<float>(0.5 * (left[n] + right[n])),
                                          std::memory_order_relaxed);
        }
        written_.store(at, std::memory_order_release);
    }

    // Audio thread: goes on from what another one holds, as an edit replaces it.
    void take_over_from(const RecentSound& old) noexcept EVENFLOW_REALTIME
    {
        const std::uint64_t written = old.written_.load(std::memory_order_relaxed);
        for (std::size_t n = 0; n < capacity; ++n) {
            samples_[n].store(old.samples_[n].load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
        }
        written_.store(written, std::memory_order_release);
    }

    // UI thread: the latest `into.size()` samples, oldest first (at most
    // `capacity`; zeros for those never written), and how many were written in all.
    std::uint64_t read(std::span<float> into) const noexcept
    {
        const std::uint64_t written = written_.load(std::memory_order_acquire);
        const std::size_t count = std::min(into.size(), capacity);
        for (std::size_t n = 0; n < count; ++n) {
            const std::uint64_t back = count - n;
            into[n] = back > written
                          ? 0.0f
                          : samples_[(written - back) % capacity].load(std::memory_order_relaxed);
        }
        std::fill(into.begin() + static_cast<std::ptrdiff_t>(count), into.end(), 0.0f);
        return written;
    }

private:
    std::array<std::atomic<float>, capacity> samples_{};
    std::atomic<std::uint64_t> written_{0};
    static_assert(std::atomic<float>::is_always_lock_free);
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
};

} // namespace evenflow::engine
