// SPDX-License-Identifier: AGPL-3.0-or-later

#include "live_midi.hpp"

#include <algorithm>

namespace evenflow::engine {

void LiveMidi::prepare(std::size_t ports)
{
    events_.assign(ports * (2 * MidiBuffer::default_capacity + spare), LiveMidiEvent{});
    ports_ = std::vector<Port>(ports);
    size_ = 0;
}

void LiveMidi::begin_block(std::span<const MidiBuffer* const> ports, std::uint32_t frames) noexcept
    EVENFLOW_REALTIME
{
    size_ = 0;
    const std::size_t count = std::min(ports.size(), ports_.size());
    for (std::size_t n = 0; n < count; ++n) {
        Port& port = ports_[n];
        port.taken = 0;
        port.due.clear();
        for (const MidiEvent& event : ports[n]->events()) {
            // Clocks and the like are not for the tracks (SYNC-10).
            if (event.frame < frames && event.message.is_channel_message()) {
                port.due.push(event.frame, event.message);
            }
        }
        port.delay.process(port.due, frames, port.frames);
    }
    while (true) {
        std::size_t earliest = count;
        std::uint32_t frame = 0;
        for (std::size_t n = 0; n < count; ++n) {
            const Port& port = ports_[n];
            if (port.taken < port.due.size()) {
                const std::uint32_t next = port.due.events()[port.taken].frame;
                if (earliest == count || next < frame) {
                    earliest = n;
                    frame = next;
                }
            }
        }
        if (earliest == count) {
            return;
        }
        Port& port = ports_[earliest];
        const auto from = static_cast<std::uint8_t>(earliest);
        port.notes.take(
            port.due.events()[port.taken].message,
            [&](const MidiMessage& message) noexcept EVENFLOW_REALTIME {
                add({.frame = frame, .port = from, .message = message});
            },
            [&](const NoteExpression& expression, std::uint8_t channel) noexcept EVENFLOW_REALTIME {
                add({.frame = frame,
                     .port = from,
                     .message = MidiMessage::note_expression(channel, expression)});
            });
        ++port.taken;
    }
}

} // namespace evenflow::engine
