// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The MIDI clock one output port sends (SYNC-1): 24 clocks for each quarter note
// while the transport plays, each on the frame of its tick, and the messages
// that start, place and stop whatever follows it.
//
// Playing from the beginning sends Start, with the first clock right after it.
// Playing from elsewhere sends Song Position at once, which counts sixteenth
// notes, so it names the next one; Continue goes out there, right before its
// clock, and the follower is then exactly where the transport is. The clocks
// before it already give the tempo. A jump while playing sends Stop first.
//
// A port whose clock is switched on while the transport plays joins in the same
// way; one whose clock is switched off is sent Stop.
//
// The engine keeps one for each port, beside the render graphs, so an edit
// changes nothing.

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>

#include <cstdint>

namespace evenflow::engine {

class MidiClock {
public:
    static constexpr Tick ticks_per_clock = ticks_per_quarter_note / 24;
    static_assert(ticks_per_clock * 24 == ticks_per_quarter_note);
    // What Song Position counts.
    static constexpr Tick ticks_per_sixteenth = ticks_per_quarter_note / 4;

    // Audio thread, once a block, before the block's notes go into `port`, so that
    // a clock leaves before the notes of its tick. `on` is the port's Sync switch.
    void process(const TransportBlock& transport, bool on, MidiBuffer& port) noexcept
        EVENFLOW_REALTIME;

    // Audio thread, as the engine stops: stops what follows the clock.
    void finish(MidiBuffer& port) noexcept EVENFLOW_REALTIME;

private:
    enum class State : std::uint8_t {
        stopped,
        placed, // Song Position is sent, and Continue is due at continue_at_
        running,
    };

    State state_ = State::stopped;
    Tick continue_at_ = 0;
};

} // namespace evenflow::engine
