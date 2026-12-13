// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Holds back what a hardware MIDI output port sends, so that a note leaves with
// the audio of the same musical time (LAT-1).
//
// The engine keeps one for each port, beside the render graphs, so an edit loses
// nothing that is on its way. The delay may change from block to block (LAT-2):
// when it shrinks, what is overdue leaves at once, in order; when it grows, what
// has not left yet waits longer.

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

class MidiDelay {
public:
    // How many messages can wait. If more do, the oldest leave before their time:
    // a lost note off would leave a note hanging.
    static constexpr std::size_t default_capacity = 8192;

    // Allocates. A block's messages (MidiBuffer::default_capacity) always fit
    // beside those that wait.
    explicit MidiDelay(std::size_t capacity = default_capacity);

    // Audio thread, once a block, when `port` holds what the block's `frames`
    // frames ask to send: puts there instead what leaves in this block with a
    // delay of `delay` frames. What does not fit in `port` leaves in the next.
    void process(MidiBuffer& port, std::uint32_t frames, std::size_t delay) noexcept
        EVENFLOW_REALTIME;

    // Audio thread, as the engine stops: sends what waits at the block's first
    // frame, but starts no note (MID-11) and sends no clock any more, only its Stop.
    void finish(MidiBuffer& port) noexcept EVENFLOW_REALTIME;

private:
    struct Waiting {
        std::uint64_t frame = 0; // when it was asked for, on the port's own count
        MidiMessage message;
    };

    [[nodiscard]] const Waiting& first() const noexcept EVENFLOW_REALTIME
    {
        return ring_[first_];
    }
    void drop_first() noexcept EVENFLOW_REALTIME;

    std::vector<Waiting> ring_;
    std::size_t capacity_;
    std::size_t first_ = 0;
    std::size_t size_ = 0;
    std::uint64_t now_ = 0; // the first frame of the block
};

} // namespace evenflow::engine
