// SPDX-License-Identifier: AGPL-3.0-or-later

#include "live_midi.hpp"

#include <algorithm>

namespace evenflow::engine {

void LiveMidi::prepare(std::size_t ports)
{
    events_.assign(ports * MidiBuffer::default_capacity, LiveMidiEvent{});
    taken_.assign(ports, 0);
    size_ = 0;
}

void LiveMidi::begin_block(std::span<const MidiBuffer* const> ports, std::uint32_t frames) noexcept
    EVENFLOW_REALTIME
{
    size_ = 0;
    const std::size_t count = std::min(ports.size(), taken_.size());
    std::fill_n(taken_.begin(), count, std::size_t{0});
    while (size_ < events_.size()) {
        std::size_t earliest = count;
        std::uint32_t frame = 0;
        for (std::size_t port = 0; port < count; ++port) {
            if (taken_[port] < ports[port]->size()) {
                const std::uint32_t next = ports[port]->events()[taken_[port]].frame;
                if (earliest == count || next < frame) {
                    earliest = port;
                    frame = next;
                }
            }
        }
        if (earliest == count || frame >= frames) {
            return;
        }
        events_[size_] = LiveMidiEvent{
            .frame = frame,
            .port = static_cast<std::uint8_t>(earliest),
            .message = ports[earliest]->events()[taken_[earliest]].message};
        ++size_;
        ++taken_[earliest];
    }
}

} // namespace evenflow::engine
