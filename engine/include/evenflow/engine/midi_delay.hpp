// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Holds back what a hardware MIDI output port sends, so that a note leaves with
// the audio of the same musical time (LAT-1).
//
// The engine keeps one for each port, beside the render graphs, so an edit loses
// nothing that is on its way. The delay may change from block to block (LAT-2):
// when it shrinks, what is overdue leaves at once, in order; when it grows, what
// has not left yet waits longer.
//
// A track's delay (TRK-30) adds to the port's for the events it sends: each is
// held for its own, set as it arrives, so that one track's notes may pass
// another's, but never their own.

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// How much more, or less, the events of one source wait (MidiEvent::source).
struct MidiSourceDelay {
    std::uint32_t source = 0;
    std::int64_t frames = 0;
};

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
    // delay of `delay` frames, and for the events of a source in `sources` that
    // one's more. What does not fit in `port` leaves in the next.
    void process(MidiBuffer& port, std::uint32_t frames, std::size_t delay,
                 std::span<const MidiSourceDelay> sources = {}) noexcept EVENFLOW_REALTIME;

    // Audio thread, as the engine stops: sends what waits at the block's first
    // frame, but starts no note (MID-11) and sends no clock any more, only its Stop.
    void finish(MidiBuffer& port) noexcept EVENFLOW_REALTIME;

private:
    struct Waiting {
        // When it was asked for, on the port's own count, with its source's delay.
        std::int64_t frame = 0;
        MidiMessage message;
        std::uint32_t source = 0;
    };

    // In the order they came; the frames of one source never go down.
    std::vector<Waiting> waiting_;
    std::size_t capacity_;
    std::size_t size_ = 0;
    std::int64_t now_ = 0; // the first frame of the block
};

} // namespace evenflow::engine
