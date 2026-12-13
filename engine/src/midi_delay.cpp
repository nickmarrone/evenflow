// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/midi_delay.hpp>

#include <algorithm>

namespace evenflow::engine {

MidiDelay::MidiDelay(std::size_t capacity)
    : ring_(capacity + MidiBuffer::default_capacity), capacity_(capacity)
{
}

void MidiDelay::drop_first() noexcept EVENFLOW_REALTIME
{
    first_ = (first_ + 1) % ring_.size();
    --size_;
}

void MidiDelay::process(MidiBuffer& port, std::uint32_t frames, std::size_t delay) noexcept
    EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    const std::uint64_t end = now_ + frames;
    if (size_ != 0 || delay != 0) {
        for (const MidiEvent& event : port.events()) {
            if (size_ < ring_.size()) {
                ring_[(first_ + size_) % ring_.size()] = {now_ + event.frame, event.message};
                ++size_;
            }
        }
        port.clear();
        while (size_ != 0 && port.size() < port.capacity()) {
            const std::uint64_t due = first().frame + delay;
            if (due >= end && size_ <= capacity_) {
                break;
            }
            const std::uint64_t leaves = std::clamp(due, now_, end - 1);
            port.push(static_cast<std::uint32_t>(leaves - now_), first().message);
            drop_first();
        }
    }
    now_ = end;
}

void MidiDelay::finish(MidiBuffer& port) noexcept EVENFLOW_REALTIME
{
    for (; size_ != 0; drop_first()) {
        const MidiMessage& message = first().message;
        if (message == MidiMessage::stop()
            || (message.is_channel_message() && !message.is_note_on())) {
            port.push(0, message);
        }
    }
}

} // namespace evenflow::engine
