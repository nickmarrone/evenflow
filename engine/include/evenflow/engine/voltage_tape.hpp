// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a CV module's output or the control of a Destination does while it is armed (REC-40): the
// corners of its line, from the audio thread to the one that records.

#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/spsc_queue.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>

namespace evenflow::engine {

// An output, in volts; or a Destination, on the travel of its control from 0 to 1, with all that
// moves it.
using TapedSignal = std::variant<ModulationSource, ModulationDestination>;

// Between two of them it goes in a straight line. Two on one frame are a jump there.
struct TapedPoint {
    std::int64_t frame = 0; // of the device, on which the song is where this is heard
    double tick = 0.0;      // of the song there
    double value = 0.0;

    friend bool operator==(const TapedPoint&, const TapedPoint&) = default;
};

class VoltageTape {
public:
    // More than a second of a voltage that has another value on each frame.
    static constexpr std::size_t capacity = std::size_t{1} << 16U;

    explicit VoltageTape(TapedSignal what) : signal(what) {}

    const TapedSignal signal;

    // ---- Audio thread
    // In order. One without need, as the value stays what it was, waits for the next.
    void add(const TapedPoint& point) noexcept EVENFLOW_REALTIME;
    // All of it has been added up to that frame.
    void reached(std::int64_t frame) noexcept EVENFLOW_REALTIME
    {
        until_.store(frame, std::memory_order_release);
    }

    // ---- The other. After the last there is, the value stays.
    [[nodiscard]] std::optional<TapedPoint> read() noexcept { return points_->try_pop(); }
    // Up to which frame of the device read() has all.
    [[nodiscard]] std::int64_t until() const noexcept
    {
        return until_.load(std::memory_order_acquire);
    }
    // Some did not find room since the last call.
    [[nodiscard]] bool lost_some() noexcept
    {
        return lost_.exchange(false, std::memory_order_relaxed);
    }

private:
    void push(const TapedPoint& point) noexcept EVENFLOW_REALTIME;

    std::unique_ptr<SpscQueue<TapedPoint, capacity>> points_ =
        std::make_unique<SpscQueue<TapedPoint, capacity>>();
    std::atomic<std::int64_t> until_{0};
    std::atomic<bool> lost_{false};
    // The audio thread's: the last that went, and one with the same value that waits.
    std::optional<TapedPoint> sent_{};
    std::optional<TapedPoint> waits_{};
};

} // namespace evenflow::engine
