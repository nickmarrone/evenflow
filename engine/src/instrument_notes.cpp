// SPDX-License-Identifier: AGPL-3.0-or-later

#include "instrument_notes.hpp"

#include <evenflow/engine/midi_buffer.hpp>

#include <algorithm>
#include <limits>

namespace evenflow::engine {
namespace {

PluginEvent note_event(PluginEvent::Kind kind, std::uint8_t pitch, std::int32_t id,
                       std::uint32_t offset, std::uint8_t velocity) noexcept EVENFLOW_REALTIME
{
    PluginEvent event;
    event.kind = kind;
    event.offset = offset;
    event.note_id = id;
    event.port = 0;
    event.channel = 0;
    event.key = pitch;
    event.value = static_cast<double>(velocity) / static_cast<double>(MidiNote::max_velocity);
    return event;
}

// A clip's notes have no velocity for their end: the one MIDI sends.
constexpr std::uint8_t end_velocity = MidiMessage::note_off(0, 0).data2;

} // namespace

void InstrumentNotes::begin_block() noexcept EVENFLOW_REALTIME
{
    skip_to(std::numeric_limits<std::uint64_t>::max());
    size_ = 0;
    next_ = 0;
}

void InstrumentNotes::note_on(std::uint8_t pitch, std::uint8_t velocity,
                              std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    // With this start, every note open has room to end.
    if (size_ + open_count_ + 2 > capacity || open_[pitch] != no_note) {
        return;
    }
    const std::int32_t id = next_id_;
    next_id_ = id == std::numeric_limits<std::int32_t>::max() ? 0 : id + 1;
    open_[pitch] = id;
    ++open_count_;
    events_[size_++] = Event{.frame = frame, .id = id, .pitch = pitch, .velocity = velocity};
}

void InstrumentNotes::note_off(std::uint8_t pitch, std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    if (open_[pitch] == no_note) {
        return; // its start was left out
    }
    events_[size_++] = Event{.frame = frame, .id = open_[pitch], .pitch = pitch, .velocity = 0};
    open_[pitch] = no_note;
    --open_count_;
}

const InstrumentNotes::Event* InstrumentNotes::take(std::uint64_t end) noexcept EVENFLOW_REALTIME
{
    return next_ < size_ && events_[next_].frame < end ? &events_[next_++] : nullptr;
}

void InstrumentNotes::send(Sandbox& sandbox, SandboxSlot slot, std::uint32_t first,
                           std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    // All of it fits (see `capacity`), so no event is refused.
    for (std::uint8_t pitch = 0; pitch < pitches; ++pitch) {
        if (owed_[pitch]) {
            owed_[pitch] = false;
            (void)sandbox.add_event(slot, note_event(PluginEvent::Kind::note_off, pitch,
                                                     playing_[pitch], 0, end_velocity));
            playing_[pitch] = no_note;
        }
    }
    while (const Event* event = take(std::uint64_t{first} + frames)) {
        const std::uint32_t offset = std::max(event->frame, first) - first;
        if (event->velocity != 0) {
            playing_[event->pitch] = event->id;
            (void)sandbox.add_event(slot, note_event(PluginEvent::Kind::note_on, event->pitch,
                                                     event->id, offset, event->velocity));
        } else if (playing_[event->pitch] == event->id) {
            playing_[event->pitch] = no_note;
            (void)sandbox.add_event(slot, note_event(PluginEvent::Kind::note_off, event->pitch,
                                                     event->id, offset, end_velocity));
        }
    }
}

void InstrumentNotes::skip(std::uint32_t first, std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    skip_to(std::uint64_t{first} + frames);
}

void InstrumentNotes::skip_to(std::uint64_t end) noexcept EVENFLOW_REALTIME
{
    while (const Event* event = take(end)) {
        if (event->velocity == 0 && playing_[event->pitch] == event->id) {
            owed_[event->pitch] = true;
        }
    }
}

} // namespace evenflow::engine
