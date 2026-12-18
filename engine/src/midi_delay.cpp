// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/midi_delay.hpp>

#include <algorithm>
#include <ranges>

namespace evenflow::engine {

MidiDelay::MidiDelay(std::size_t capacity)
    : waiting_(capacity + MidiBuffer::default_capacity), capacity_(capacity)
{
}

void MidiDelay::process(MidiBuffer& port, std::uint32_t frames, std::size_t delay,
                        std::span<const MidiSourceDelay> sources) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    const std::int64_t end = now_ + frames;
    const bool tagged =
        std::ranges::any_of(port.events(), [](const MidiEvent& event) { return event.source != 0; });
    if (size_ != 0 || delay != 0 || tagged) {
        const auto extra = [sources](std::uint32_t source) noexcept EVENFLOW_REALTIME {
            for (const MidiSourceDelay& entry : sources) {
                if (entry.source == source) {
                    return entry.frames;
                }
            }
            return std::int64_t{0};
        };
        for (const MidiEvent& event : port.events()) {
            if (size_ == waiting_.size()) {
                break;
            }
            std::int64_t frame = now_ + event.frame + extra(event.source);
            // A track's events keep their order when its delay shrinks.
            for (std::size_t n = 0; n < size_; ++n) {
                if (waiting_[n].source == event.source) {
                    frame = std::max(frame, waiting_[n].frame);
                }
            }
            waiting_[size_++] = {.frame = frame, .message = event.message, .source = event.source};
        }
        port.clear();
        // What is due leaves, in the order it came, and so do the oldest of too many.
        std::size_t kept = 0;
        const auto signed_delay = static_cast<std::int64_t>(delay);
        for (std::size_t n = 0; n < size_; ++n) {
            const Waiting& event = waiting_[n];
            const std::int64_t due = event.frame + signed_delay;
            const bool overflowing = size_ - n + kept > capacity_;
            if ((due < end || overflowing) && port.size() < port.capacity()) {
                const std::int64_t leaves = std::clamp(due, now_, end - 1);
                port.push(static_cast<std::uint32_t>(leaves - now_), event.message);
            } else {
                waiting_[kept++] = event;
            }
        }
        size_ = kept;
    }
    now_ = end;
}

void MidiDelay::finish(MidiBuffer& port) noexcept EVENFLOW_REALTIME
{
    for (const Waiting& event : std::span(waiting_).first(size_)) {
        const MidiMessage& message = event.message;
        if (message == MidiMessage::stop()
            || (message.is_channel_message() && !message.is_note_on())) {
            port.push(0, message);
        }
    }
    size_ = 0;
}

} // namespace evenflow::engine
