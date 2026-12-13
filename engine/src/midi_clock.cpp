// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/midi_clock.hpp>

namespace evenflow::engine {

namespace {

// The first multiple of `step` at or after `tick` (>= 0).
constexpr Tick next_multiple(Tick tick, Tick step) noexcept
{
    return (tick + step - 1) / step * step;
}

} // namespace

void MidiClock::process(const TransportBlock& transport, bool on, MidiBuffer& port) noexcept
    EVENFLOW_REALTIME
{
    if (transport.frames() == 0) {
        return;
    }
    const bool plays = on && transport.playing();
    if (!plays || transport.starts()) {
        finish(port);
    }
    if (!plays) {
        return;
    }
    if (state_ == State::stopped) {
        if (transport.first_tick() == 0) {
            port.push(0, MidiMessage::start());
            state_ = State::running;
        } else {
            continue_at_ = next_multiple(transport.first_tick(), ticks_per_sixteenth);
            port.push(0, MidiMessage::song_position(continue_at_ / ticks_per_sixteenth));
            state_ = State::placed;
        }
    }
    for (Tick tick = next_multiple(transport.first_tick(), ticks_per_clock);
         transport.contains(tick); tick += ticks_per_clock) {
        const std::uint32_t frame = transport.sample_offset(tick);
        if (state_ == State::placed && tick == continue_at_) {
            port.push(frame, MidiMessage::continue_playing());
            state_ = State::running;
        }
        port.push(frame, MidiMessage::clock());
    }
}

void MidiClock::finish(MidiBuffer& port) noexcept EVENFLOW_REALTIME
{
    if (state_ == State::running) {
        port.push(0, MidiMessage::stop());
    }
    state_ = State::stopped;
}

} // namespace evenflow::engine
