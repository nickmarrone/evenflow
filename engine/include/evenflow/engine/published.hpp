// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>

#include <atomic>

namespace evenflow::engine {

// A value that the audio thread publishes for the UI thread, which reads it
// whenever it likes. It can be part of a node's `playing`: taking it over copies
// what was published last, so that the UI sees no gap between two graphs.
template <class T>
class Published {
public:
    Published() = default;
    explicit Published(T value) noexcept : value_(value) {}
    Published(const Published& previous) noexcept : value_(previous.read()) {}
    ~Published() = default;
    // Audio thread.
    Published& operator=(const Published& previous) noexcept EVENFLOW_REALTIME
    {
        publish(previous.read());
        return *this;
    }
    void publish(T value) noexcept EVENFLOW_REALTIME
    {
        value_.store(value, std::memory_order_relaxed);
    }
    [[nodiscard]] T read() const noexcept EVENFLOW_REALTIME
    {
        return value_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<T> value_{};
    static_assert(std::atomic<T>::is_always_lock_free);
};

} // namespace evenflow::engine
