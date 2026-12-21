// SPDX-License-Identifier: AGPL-3.0-or-later

#include "instrument_notes.hpp"

#include <evenflow/engine/midi_buffer.hpp>

#include <algorithm>
#include <limits>

namespace evenflow::engine {
namespace {

PluginEvent note_event(PluginEvent::Kind kind, std::uint8_t channel, std::uint8_t pitch,
                       std::int32_t id, std::uint32_t offset,
                       std::uint8_t velocity) noexcept EVENFLOW_REALTIME
{
    PluginEvent event;
    event.kind = kind;
    event.offset = offset;
    event.note_id = id;
    event.port = 0;
    event.channel = channel;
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
    in_order_ = true;
}

void InstrumentNotes::push(std::uint32_t frame, Key key, std::uint8_t velocity) noexcept
    EVENFLOW_REALTIME
{
    in_order_ = in_order_ && (size_ == 0 || events_[size_ - 1].frame <= frame);
    events_[size_] = Event{.frame = frame,
                           .order = static_cast<std::uint16_t>(size_),
                           .key = key,
                           .velocity = velocity};
    ++size_;
}

bool InstrumentNotes::note_on(TrackId from, std::uint8_t channel, std::uint8_t pitch,
                              std::uint8_t velocity, std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    // With this start, every note held has room to end.
    if (held_ == max_held || size_ + held_ + 2 > capacity) {
        return false;
    }
    const Held note{.from = from, .key = static_cast<Key>(channel * pitches + pitch)};
    held_notes_[held_++] = note;
    push(frame, note.key, velocity);
    return true;
}

void InstrumentNotes::note_off(TrackId from, std::uint8_t channel, std::uint8_t pitch,
                               std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    const Held note{.from = from, .key = static_cast<Key>(channel * pitches + pitch)};
    const auto end = held_notes_.begin() + static_cast<std::ptrdiff_t>(held_);
    const auto found = std::find(held_notes_.begin(), end, note);
    if (found == end || size_ == capacity) {
        return; // its start did not come here
    }
    *found = held_notes_[--held_];
    push(frame, note.key, 0);
}

const InstrumentNotes::Event* InstrumentNotes::take(std::uint64_t end) noexcept EVENFLOW_REALTIME
{
    if (!in_order_) {
        in_order_ = true;
        std::sort(events_.begin() + static_cast<std::ptrdiff_t>(next_),
                  events_.begin() + static_cast<std::ptrdiff_t>(size_),
                  [](const Event& a, const Event& b) noexcept EVENFLOW_REALTIME {
                      return a.frame != b.frame ? a.frame < b.frame : a.order < b.order;
                  });
    }
    return next_ < size_ && events_[next_].frame < end ? &events_[next_++] : nullptr;
}

void InstrumentNotes::send(Sandbox& sandbox, SandboxSlot slot, std::uint32_t first,
                           std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    // All of it fits (see `capacity`), so no event is refused. A pitch that is started
    // again while it sounds ends once more than it is told to, and that uses the room of
    // an end that will tell the plugin nothing.
    const auto tell = [&](PluginEvent::Kind kind, std::size_t key, std::uint32_t offset,
                          std::uint8_t velocity) noexcept EVENFLOW_REALTIME {
        (void)sandbox.add_event(slot, note_event(kind, static_cast<std::uint8_t>(key / pitches),
                                                 static_cast<std::uint8_t>(key % pitches),
                                                 playing_[key], offset, velocity));
    };
    const auto end = [&](std::size_t key, std::uint32_t offset) noexcept EVENFLOW_REALTIME {
        if (playing_[key] != no_note) {
            tell(PluginEvent::Kind::note_off, key, offset, end_velocity);
            playing_[key] = no_note;
        }
    };
    for (std::size_t key = 0; owed_count_ != 0 && key < keys; ++key) {
        if (owed_[key]) {
            owed_[key] = false;
            --owed_count_;
            end(key, 0);
        }
    }
    while (const Event* event = take(std::uint64_t{first} + frames)) {
        const std::uint32_t offset = std::max(event->frame, first) - first;
        std::uint16_t& players = players_[event->key];
        if (event->velocity != 0) {
            end(event->key, offset);
            ++players;
            playing_[event->key] = next_id_;
            next_id_ = next_id_ == std::numeric_limits<std::int32_t>::max() ? 0 : next_id_ + 1;
            tell(PluginEvent::Kind::note_on, event->key, offset, event->velocity);
        } else if (players != 0 && --players == 0) {
            end(event->key, offset);
        }
    }
}

void InstrumentNotes::skip(std::uint32_t first, std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    skip_to(std::uint64_t{first} + frames);
}

void InstrumentNotes::owe_end(Key key) noexcept EVENFLOW_REALTIME
{
    if (playing_[key] != no_note && !owed_[key]) {
        owed_[key] = true;
        ++owed_count_;
    }
}

void InstrumentNotes::skip_to(std::uint64_t end) noexcept EVENFLOW_REALTIME
{
    while (const Event* event = take(end)) {
        std::uint16_t& players = players_[event->key];
        if (event->velocity != 0) {
            owe_end(event->key); // the note that ends for this one, which is lost
            ++players;
        } else if (players != 0 && --players == 0) {
            owe_end(event->key);
        }
    }
}

} // namespace evenflow::engine
