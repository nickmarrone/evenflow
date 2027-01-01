// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the clips of a MIDI Track send, held back while the track is played live: then nothing
// waits after its Devices, so its clips wait before them (LAT-8).

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

class WaitingNotes {
public:
    // More than that, and the oldest leave before their time: a lost note off would leave a
    // note hanging.
    static constexpr std::size_t capacity = 512;

    // Audio thread, all of them. Before a block's notes: how late they are to leave.
    void set_delay(std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        delay_ = static_cast<std::int64_t>(frames);
    }
    // Whether what comes now has to wait, for its time or for what came before it.
    [[nodiscard]] bool holds() const noexcept EVENFLOW_REALTIME { return delay_ > 0 || size_ > 0; }

    // `ticks`: how long a note that starts is. `leave(message, frame, ticks)` is called for one
    // that finds no room.
    template <typename Leave>
    void add(const MidiMessage& message, std::uint32_t frame, double ticks, const Leave& leave) noexcept
        EVENFLOW_REALTIME
    {
        if (size_ == capacity) {
            leave(waiting_[first_].message, frame, waiting_[first_].ticks);
            drop_first();
        }
        const std::int64_t due = std::max(now_ + frame + delay_, last_);
        waiting_[(first_ + size_) % capacity] = {.due = due, .message = message, .ticks = ticks};
        ++size_;
        last_ = due;
    }

    // At the end of a block of `frames` frames: calls `leave(message, frame, ticks)` for all that is
    // due in it, in order.
    template <typename Leave>
    void leave_until(std::uint32_t frames, const Leave& leave) noexcept EVENFLOW_REALTIME
    {
        const std::int64_t end = now_ + frames;
        while (size_ > 0 && waiting_[first_].due < end) {
            const Waiting& next = waiting_[first_];
            leave(next.message,
                  static_cast<std::uint32_t>(std::max<std::int64_t>(0, next.due - now_)), next.ticks);
            drop_first();
        }
        now_ = end;
    }

    void clear() noexcept EVENFLOW_REALTIME { size_ = 0; }

private:
    struct Waiting {
        std::int64_t due = 0; // on its own count of frames
        MidiMessage message{};
        double ticks = 0.0;
    };

    void drop_first() noexcept EVENFLOW_REALTIME
    {
        first_ = (first_ + 1) % capacity;
        --size_;
    }

    std::array<Waiting, capacity> waiting_{};
    std::size_t first_ = 0;
    std::size_t size_ = 0;
    std::int64_t now_ = 0;
    std::int64_t last_ = 0; // none leaves before the one that came before it
    std::int64_t delay_ = 0;
};

} // namespace evenflow::engine
