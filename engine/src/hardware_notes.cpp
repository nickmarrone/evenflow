// SPDX-License-Identifier: AGPL-3.0-or-later
#include "hardware_notes.hpp"

#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/sandbox.hpp>

#include <algorithm>
#include <limits>

namespace evenflow::engine {

namespace {

void put(const HardwareWay& way, std::uint32_t frame, MidiMessage message,
         std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME
{
    if (way.port < ports.size()) {
        message.status = static_cast<std::uint8_t>((message.status & 0xF0U) | way.channel);
        (void)ports[way.port]->push(frame, message, way.source());
    }
}

constexpr std::uint8_t note_off = 0x80;
constexpr std::uint8_t control_change = 0xB0;
constexpr std::uint8_t all_notes_off = 123;

} // namespace

PortNotes::PortNotes() : events_(Sandbox::event_capacity) {}

void HardwareNotes::end_others(std::span<const HardwareWay> ways,
                               std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME
{
    std::size_t kept = 0;
    for (std::size_t n = 0; n < count_; ++n) {
        if (std::find(ways.begin(), ways.end(), held_[n].way) != ways.end()) {
            held_[kept++] = held_[n];
        } else {
            put(held_[n].way, 0, {note_off, held_[n].pitch, 0}, ports);
        }
    }
    count_ = kept;
}

void HardwareNotes::send(const HardwareWay& way, std::span<const MidiEvent> events,
                         std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME
{
    for (const MidiEvent& event : events) {
        const bool starts = event.message.is_note_on();
        if (!starts && !event.message.is_note_off()) {
            put(way, event.frame, event.message, ports);
            continue;
        }
        const auto end = held_.begin() + static_cast<std::ptrdiff_t>(count_);
        const auto held = std::find_if(held_.begin(), end, [&](const Held& each) {
            return each.way == way && each.pitch == event.message.data1;
        });
        if (starts && held != end) {
            // Two of its tracks play it on channels of their own, which are one here.
            put(way, event.frame, {note_off, held->pitch, 0}, ports);
            put(way, event.frame, event.message, ports);
            held->times = held->times == std::numeric_limits<std::uint8_t>::max()
                              ? held->times
                              : static_cast<std::uint8_t>(held->times + 1);
        } else if (starts && count_ < max_held) {
            held_[count_++] = {.way = way, .pitch = event.message.data1, .times = 1};
            put(way, event.frame, event.message, ports);
        } else if (!starts && held != end && --held->times == 0) {
            put(way, event.frame, event.message, ports);
            *held = held_[--count_];
        }
    }
}

void HardwareNotes::clear(const HardwareWay& way, std::span<MidiBuffer* const> ports) noexcept
    EVENFLOW_REALTIME
{
    const auto end = held_.begin() + static_cast<std::ptrdiff_t>(count_);
    const auto others = std::remove_if(held_.begin(), end,
                                       [&way](const Held& each) { return each.way == way; });
    count_ = static_cast<std::size_t>(others - held_.begin());
    put(way, 0, {control_change, all_notes_off, 0}, ports);
}

} // namespace evenflow::engine
