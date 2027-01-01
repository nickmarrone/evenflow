// SPDX-License-Identifier: AGPL-3.0-or-later

#include "instrument_notes.hpp"

#include <evenflow/engine/midi_buffer.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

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

PluginEvent control_event(const MidiMessage& message, std::uint32_t offset) noexcept
    EVENFLOW_REALTIME
{
    PluginEvent event;
    event.kind = PluginEvent::Kind::midi;
    event.offset = offset;
    event.port = 0;
    event.channel = message.channel();
    event.midi = {message.status, message.data1, message.data2};
    return event;
}

} // namespace

void InstrumentNotes::take_over_from(const InstrumentNotes& before) noexcept EVENFLOW_REALTIME
{
    const Tuning* const tuning = tuning_;
    const std::optional<double> range = bend_range_;
    const ExpressionWay way = way_;
    *this = before;
    tuning_ = tuning;
    bend_range_ = range;
    way_ = way;
}

void InstrumentNotes::begin_block() noexcept EVENFLOW_REALTIME
{
    skip_to(std::numeric_limits<std::uint64_t>::max());
    size_ = 0;
    next_ = 0;
    bends_due_ = 0;
    in_order_ = true;
}

void InstrumentNotes::push(std::uint32_t frame, const Held& note, std::uint8_t velocity,
                           std::optional<NoteVoices::Place> voice) noexcept EVENFLOW_REALTIME
{
    in_order_ = in_order_ && (size_ == 0 || events_[size_ - 1].frame <= frame);
    events_[size_] = Event{.frame = frame,
                           .order = static_cast<std::uint16_t>(size_),
                           .key = note.key,
                           .velocity = velocity,
                           .from = note.from,
                           .voice = voice,
                           .control = {}};
    ++size_;
}

void InstrumentNotes::control(const MidiMessage& message, std::uint32_t frame) noexcept
    EVENFLOW_REALTIME
{
    // With this, every note held has room to end.
    const std::size_t bends = bend_range_ && message.is_pitch_bend() ? BendChannels::count : 0;
    if (size_ + bends_due_ + held_ + 1 + bends > capacity) {
        return;
    }
    bends_due_ += bends;
    push(frame, {}, 0);
    events_[size_ - 1].control = message;
}

void InstrumentNotes::owe_control(const MidiMessage& message) noexcept EVENFLOW_REALTIME
{
    const auto end = owed_controls_.begin() + static_cast<std::ptrdiff_t>(owed_control_count_);
    const auto found =
        std::find_if(owed_controls_.begin(), end, [&](const MidiMessage& each) noexcept {
            return each.status == message.status
                   && (!message.is_control_change() || each.data1 == message.data1)
                   && (!message.is_note_expression()
                       || (each.data1 == message.data1
                           && each.expression_kind == message.expression_kind));
        });
    if (found != end) {
        *found = message;
    } else if (owed_control_count_ < max_owed_controls) {
        owed_controls_[owed_control_count_++] = message;
    }
}

bool InstrumentNotes::note_on(TrackId from, std::uint8_t channel, std::uint8_t pitch,
                              std::uint8_t velocity, std::uint32_t frame,
                              std::optional<NoteVoices::Place> voice,
                              double tune) noexcept EVENFLOW_REALTIME
{
    if (tuning_ != nullptr) {
        if (!tuning_->plays(pitch)) {
            return true; // it is silent, and its end does nothing
        }
        tune += tuning_->offset(pitch);
    }
    // With this start, every note held has room to end.
    const std::size_t bends = way_ == ExpressionWay::each_note && !bend_range_
                                  ? 0
                                  : BendChannels::to_start;
    if (held_ == max_held || size_ + bends_due_ + held_ + 2 + bends > capacity) {
        return false;
    }
    bends_due_ += bends;
    const Held note{.from = from, .key = static_cast<Key>(channel * pitches + pitch)};
    held_notes_[held_++] = note;
    push(frame, note, velocity, voice);
    events_[size_ - 1].tune = tune;
    return true;
}

void InstrumentNotes::note_off(TrackId from, std::uint8_t channel, std::uint8_t pitch,
                               std::uint32_t frame, std::uint8_t release) noexcept
    EVENFLOW_REALTIME
{
    const Held note{.from = from, .key = static_cast<Key>(channel * pitches + pitch)};
    const auto end = held_notes_.begin() + static_cast<std::ptrdiff_t>(held_);
    const auto found = std::find(held_notes_.begin(), end, note);
    if (found == end || size_ == capacity) {
        return; // its start did not come here
    }
    *found = held_notes_[--held_];
    push(frame, note, 0);
    events_[size_ - 1].release = release;
}

void InstrumentNotes::keep_out(const Event& event) noexcept EVENFLOW_REALTIME
{
    // Never more than the tracks hold at once, which is at most as many.
    if (kept_out_count_ < max_held) {
        kept_out_[kept_out_count_++] = {.from = event.from, .key = event.key};
    }
}

bool InstrumentNotes::take_kept_out(const Event& event) noexcept EVENFLOW_REALTIME
{
    const auto end = kept_out_.begin() + static_cast<std::ptrdiff_t>(kept_out_count_);
    const auto found =
        std::find(kept_out_.begin(), end, Held{.from = event.from, .key = event.key});
    if (found == end) {
        return false;
    }
    *found = kept_out_[--kept_out_count_];
    return true;
}

void InstrumentNotes::wake(std::uint32_t first) noexcept EVENFLOW_REALTIME
{
    skip_to(first);
    resting_ = false;
}

bool InstrumentNotes::silent() const noexcept EVENFLOW_REALTIME
{
    return owed_count_ == 0
           && std::all_of(playing_.begin(), playing_.end(),
                          [](std::int32_t id) noexcept { return id == no_note; });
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
                           std::uint32_t frames, std::span<const LayerChoice> choices,
                           const DestinationValues& values) noexcept EVENFLOW_REALTIME
{
    send_through(
        [&sandbox, slot](const PluginEvent& event) noexcept EVENFLOW_REALTIME {
            (void)sandbox.add_event(slot, event);
        },
        first, frames, choices, values);
}

void InstrumentNotes::send(PortNotes& port, std::uint32_t first, std::uint32_t frames,
                           std::span<const LayerChoice> choices,
                           const DestinationValues& values) noexcept EVENFLOW_REALTIME
{
    send_through(
        [&port, first](const PluginEvent& event) noexcept EVENFLOW_REALTIME {
            const auto channel = static_cast<std::uint8_t>(event.channel);
            const auto pitch = static_cast<std::uint8_t>(event.key);
            const std::uint32_t frame = first + event.offset;
            if (event.kind == PluginEvent::Kind::midi) {
                port.push(frame, {event.midi[0], event.midi[1], event.midi[2]});
            } else if (event.kind == PluginEvent::Kind::note_on) {
                port.push(frame, MidiMessage::note_on(channel, pitch,
                                                      static_cast<std::uint8_t>(std::lround(
                                                          event.value * MidiNote::max_velocity))));
            } else {
                port.push(frame, MidiMessage::note_off(channel, pitch,
                                                       static_cast<std::uint8_t>(std::lround(
                                                           event.value * MidiNote::max_velocity))));
            }
        },
        first, frames, choices, values);
}

template <typename Add>
void InstrumentNotes::send_through(const Add& add, std::uint32_t first, std::uint32_t frames,
                                   std::span<const LayerChoice> choices,
                                   const DestinationValues& values) noexcept EVENFLOW_REALTIME
{
    for (Sounding& each : sounding_) {
        each.started = false;
    }
    // All of it fits (see `capacity`), so no event is refused. A pitch that is started
    // again while it sounds ends once more than it is told to, and that uses the room of
    // an end that will tell the plugin nothing.
    const auto recent_bend = [this](std::uint8_t channel) noexcept EVENFLOW_REALTIME {
        const double bend = std::clamp(all_bent_ + recent_bent_ / usual_range, -1.0, 1.0);
        return MidiMessage::pitch_bend(
            channel, MidiMessage::no_bend
                         + static_cast<int>(std::lround(bend * (bend < 0.0 ? 8192.0 : 8191.0))));
    };
    const auto tell = [&](PluginEvent::Kind kind, std::size_t key, std::uint32_t offset,
                          std::uint8_t velocity, double tune = 0.0) noexcept EVENFLOW_REALTIME {
        BendChannels::Place to{.channel = static_cast<std::uint8_t>(key / pitches),
                               .pitch = static_cast<std::uint8_t>(key % pitches)};
        const auto as = static_cast<BendChannels::Key>(key);
        const auto bend = [&](const MidiMessage& message) noexcept EVENFLOW_REALTIME {
            add(control_event(message, offset));
        };
        if (kind == PluginEvent::Kind::note_off) {
            if (const BendChannels::Place* const found = bends_.find(as)) {
                to = *found;
                bends_.end(as);
            }
        } else if (const std::optional<double> range = channel_range()) {
            to = bends_.start(as, to.pitch + tune, *range, bend);
            tune = 0.0;
        } else {
            bends_.leave(bend);
            if (way_ == ExpressionWay::most_recent) {
                // The note before it has nothing to say any more (VOX-4).
                recent_ = static_cast<Key>(key);
                if (std::exchange(recent_bent_, 0.0) != 0.0) {
                    bend(recent_bend(to.channel));
                }
                if (std::exchange(recent_moved_, false)) {
                    for (const NoteExpressionKind each :
                         {NoteExpressionKind::pressure, NoteExpressionKind::slide}) {
                        bend(BendChannels::channel_message(to.channel, {each, 0, neutral(each)}));
                    }
                }
            }
        }
        if (kind == PluginEvent::Kind::note_on) {
            tuned_[key] = static_cast<float>(tune);
        }
        PluginEvent event =
            note_event(kind, to.channel, to.pitch, playing_[key], offset, velocity);
        event.tune = tune;
        add(event);
    };
    const auto express = [&](const MidiMessage& message, std::uint32_t offset) noexcept
        EVENFLOW_REALTIME {
            const auto key = static_cast<Key>(message.channel() * pitches + message.data1);
            if (playing_[key] == no_note) {
                return;
            }
            const NoteExpression of = message.note_expression();
            const auto send = [&](const MidiMessage& each) noexcept EVENFLOW_REALTIME {
                add(control_event(each, offset));
            };
            if (const std::optional<double> range = channel_range()) {
                if (of.kind == NoteExpressionKind::bend) {
                    bends_.bend_note(key, of.value, *range, send);
                } else {
                    bends_.press(key, of, send);
                }
            } else if (way_ == ExpressionWay::each_note) {
                PluginEvent event = note_event(PluginEvent::Kind::note_expression,
                                               message.channel(), message.data1, playing_[key],
                                               offset, 0);
                const bool bends = of.kind == NoteExpressionKind::bend;
                event.id = bends ? expression_tuning
                           : of.kind == NoteExpressionKind::slide ? expression_slide
                                                                   : expression_pressure;
                event.value = of.value + (bends ? static_cast<double>(tuned_[key]) : 0.0);
                add(event);
            } else if (key == recent_) {
                if (of.kind == NoteExpressionKind::bend) {
                    recent_bent_ = of.value;
                    send(recent_bend(message.channel()));
                } else {
                    recent_moved_ = true;
                    send(BendChannels::channel_message(message.channel(), of));
                }
            }
        };
    const auto move = [&](const MidiMessage& message, std::uint32_t offset) noexcept
        EVENFLOW_REALTIME {
            if (message.is_note_expression()) {
                express(message, offset);
            } else if (!bend_range_) {
                if (message.is_pitch_bend()) {
                    all_bent_ = message.bend();
                }
                // Of a zone it is on the first channel, which is for all of its notes.
                add(control_event(way_ == ExpressionWay::channels
                                      ? message.on_channel(bends_.for_all())
                                  : way_ == ExpressionWay::most_recent && message.is_pitch_bend()
                                      ? recent_bend(message.channel())
                                      : message,
                                  offset));
            } else if (message.is_pitch_bend()) {
                bends_.bend_all(message.bend(), [&](const MidiMessage& each) noexcept
                                                    EVENFLOW_REALTIME {
                                                        add(control_event(each, offset));
                                                    });
            } else {
                add(control_event(message.on_channel(bends_.for_all()), offset));
            }
        };
    const auto end = [&](std::size_t key, std::uint32_t offset,
                         std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME {
        if (playing_[key] != no_note) {
            tell(PluginEvent::Kind::note_off, key, offset, release);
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
    for (std::size_t n = 0; n < owed_control_count_; ++n) {
        move(owed_controls_[n], 0);
    }
    owed_control_count_ = 0;
    while (const Event* event = take(std::uint64_t{first} + frames)) {
        const std::uint32_t offset = std::max(event->frame, first) - first;
        if (event->control.status != 0) {
            move(event->control, offset);
            continue;
        }
        std::uint16_t& players = players_[event->key];
        if (event->velocity != 0) {
            const std::uint8_t velocity =
                velocity_chosen(choices, values, offset, event->velocity);
            if (velocity == 0) {
                keep_out(*event);
                continue;
            }
            end(event->key, offset);
            if (channel_range() && bends_.full()) {
                end(bends_.oldest(), offset);
            }
            ++players;
            playing_[event->key] = next_id_;
            next_id_ = next_id_ == std::numeric_limits<std::int32_t>::max() ? 0 : next_id_ + 1;
            tell(PluginEvent::Kind::note_on, event->key, offset, velocity,
                 event->tune);
            add_sounding(*event, offset);
        } else if (take_kept_out(*event)) {
            continue;
        } else if (players != 0 && --players == 0) {
            end(event->key, offset, event->release);
        }
    }
}

void InstrumentNotes::add_sounding(const Event& event, std::uint32_t offset) noexcept
    EVENFLOW_REALTIME
{
    if (!event.voice) {
        return;
    }
    // In place of the note that had the voice, or else where there is room; with none it has
    // only the modulation that all have.
    Sounding* place = nullptr;
    for (Sounding& each : sounding_) {
        if (each.in_use && each.from == event.from && each.voice == event.voice->voice) {
            place = &each;
            break;
        }
        if (place == nullptr && !each.in_use) {
            place = &each;
        }
    }
    if (place != nullptr) {
        if (sounds_ == 0) {
            sounds_from_ = event.from;
        } else if (sounds_from_ != event.from) {
            sounds_from_.reset();
        }
        sounds_ += place->in_use ? 0 : 1;
        *place = {.in_use = true,
                  .started = true,
                  .offset = offset,
                  .from = event.from,
                  .voice = event.voice->voice,
                  .began = event.voice->began,
                  .id = playing_[event.key],
                  .key = event.key};
        if (const BendChannels::Place* const sent =
                bends_.find(static_cast<BendChannels::Key>(event.key))) {
            place->key = static_cast<Key>(sent->channel * pitches + sent->pitch);
        }
    }
}

void InstrumentNotes::end(std::span<const EndedNote> notes) noexcept EVENFLOW_REALTIME
{
    tells_ends_ = tells_ends_ || !notes.empty();
    for (const EndedNote& note : notes) {
        for (Sounding& each : sounding_) {
            const bool same = note.note_id >= 0
                                  ? each.id == note.note_id
                                  : (note.key < 0 || note.key == each.pitch())
                                        && (note.channel < 0 || note.channel == each.channel());
            each.ended = each.ended || (each.in_use && same);
        }
    }
}

void InstrumentNotes::follow(TrackId from, const NoteVoices& voices,
                             std::bitset<NoteVoices::count>& known,
                             std::bitset<NoteVoices::count>& plays) noexcept EVENFLOW_REALTIME
{
    // Every track asks every Instrument, and most of those play for one track only.
    if (sounds_ == 0 || (sounds_from_ && *sounds_from_ != from)) {
        return;
    }
    for (Sounding& each : sounding_) {
        if (!each.in_use || each.from != from) {
            continue;
        }
        const NoteVoices::Voice& voice = voices.voice(each.voice);
        if (!voice.in_use || voice.began != each.began) {
            each.in_use = false;
            --sounds_;
        } else if (tells_ends_) {
            known[each.voice] = true;
            plays[each.voice] = plays[each.voice] || !each.ended;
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
        if (event->control.status != 0) {
            owe_control(event->control);
            continue;
        }
        std::uint16_t& players = players_[event->key];
        if (event->velocity != 0 && resting_) {
            keep_out(*event);
        } else if (event->velocity == 0 && take_kept_out(*event)) {
            continue;
        } else if (event->velocity != 0) {
            owe_end(event->key); // the note that ends for this one, which is lost
            ++players;
        } else if (players != 0 && --players == 0) {
            owe_end(event->key);
        }
    }
}

} // namespace evenflow::engine
