// SPDX-License-Identifier: AGPL-3.0-or-later

#include "track_notes.hpp"

#include "instrument_notes.hpp"
#include "note_zones.hpp"
#include "pitch_gate_voices.hpp"
#include "taken_notes.hpp"

#include <algorithm>

namespace evenflow::engine {
namespace {

constexpr std::uint8_t bit_of(NoteSource source) noexcept
{
    return static_cast<std::uint8_t>(1U << static_cast<unsigned>(source));
}

} // namespace

// ---- NoteTape -----------------------------------------------------------------

void NoteTape::add(const LiveMidiEvent& event, NoteVoices::Place voice) noexcept EVENFLOW_REALTIME
{
    // Nearly always at the end: only what several play is not in order.
    std::size_t place = size_++;
    for (; place > 0 && events_[place - 1].frame > event.frame; --place) {
        events_[place] = events_[place - 1];
        voices_[place] = voices_[place - 1];
    }
    events_[place] = event;
    voices_[place] = voice;
}

bool NoteTape::has_room() const noexcept EVENFLOW_REALTIME
{
    // With this start, every note that sounds has room to end.
    constexpr std::size_t pitches = MidiNote::max_pitch + 1U;
    return size_ + 1 + pitches <= events_.size();
}

void NoteTape::note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                       NoteVoices::Place voice, double ticks) noexcept EVENFLOW_REALTIME
{
    if (has_room()) {
        add({.frame = frame,
             .port = 0,
             .message = MidiMessage::note_on(0, pitch, velocity),
             .tune = voice.tune,
             .ticks = ticks},
            voice);
    }
}

void NoteTape::note_off(std::uint8_t pitch, std::uint32_t frame,
                        std::uint8_t release) noexcept EVENFLOW_REALTIME
{
    if (size_ < events_.size()) {
        add({.frame = frame, .port = 0, .message = MidiMessage::note_off(0, pitch, release)}, {});
    }
}

void NoteTape::control(const MidiMessage& message, std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    if (has_room()) {
        add({.frame = frame, .port = 0, .message = message.on_channel(0)}, {});
    }
}

// ---- TrackInstrument ----------------------------------------------------------

bool TrackInstrument::note_on(TrackId from, std::uint8_t channel, std::uint8_t pitch,
                              std::uint8_t velocity, std::uint32_t frame,
                              std::optional<NoteVoices::Place> voice, double tune,
                              double ticks) const noexcept EVENFLOW_REALTIME
{
    return taken != nullptr
               ? taken->note_on(from, pitch, velocity, frame, tune, ticks)
               : notes->note_on(from, channel, pitch, velocity, frame, voice, tune);
}

void TrackInstrument::note_off(TrackId from, std::uint8_t channel, std::uint8_t pitch,
                               std::uint32_t frame,
                               std::uint8_t release) const noexcept EVENFLOW_REALTIME
{
    if (taken != nullptr) {
        taken->note_off(from, pitch, frame, release);
    } else {
        notes->note_off(from, channel, pitch, frame, release);
    }
}

void TrackInstrument::control(const MidiMessage& message, std::uint32_t frame) const noexcept
    EVENFLOW_REALTIME
{
    if (taken != nullptr) {
        taken->control(message, frame);
    } else {
        notes->control(message, frame);
    }
}

// ---- TrackVoices --------------------------------------------------------------

void TrackVoices::begin_block() const noexcept EVENFLOW_REALTIME
{
    voices->begin_block();
    if (waiting != nullptr) {
        waiting->begin_block();
    }
}

void TrackVoices::note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                          NoteVoices::Place voice) const noexcept EVENFLOW_REALTIME
{
    if (waiting != nullptr) {
        waiting->note_on(pitch, velocity, frame, voice);
    } else {
        voices->note_on(pitch, velocity, frame, voice);
    }
}

void TrackVoices::note_off(std::uint8_t pitch, std::uint32_t frame) const noexcept EVENFLOW_REALTIME
{
    if (waiting != nullptr) {
        waiting->note_off(pitch, frame);
    } else {
        voices->note_off(pitch, frame);
    }
}

void TrackVoices::control(const MidiMessage& message, std::uint32_t frame) const noexcept
    EVENFLOW_REALTIME
{
    if (waiting != nullptr) {
        waiting->control(message, frame);
    } else {
        voices->control(message, frame);
    }
}

// ---- TrackNotes ---------------------------------------------------------------

void TrackNotes::begin_block(const MidiDestination& to, const NoteOutputs& out) noexcept
    EVENFLOW_REALTIME
{
    if (!(sent_to_ == to)) {
        end_all(out);
        if (told_zone_) { // that port has its channels back
            NoteOutputs without = out;
            without.mpe = std::nullopt;
            tell_zone(without);
        }
        sent_to_ = to;
    }
    if (told_zone_ != out.mpe) {
        tell_zone(out);
    }
}

void TrackNotes::tell_zone(const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    MidiBuffer* const port = sent_to_.instruments ? nullptr : port_of(out);
    if (port == nullptr) {
        return; // once there is one
    }
    for (std::uint8_t pitch = 0; pitch < pitches; ++pitch) {
        end_at_port(pitch, 0, out); // on the channel it is on
    }
    const auto send = [&](std::uint8_t channel, std::uint8_t controller, std::uint8_t value)
                          noexcept EVENFLOW_REALTIME {
        port->push(0, MidiMessage::control_change(channel, controller, value),
                   static_cast<std::uint32_t>(sent_to_.source));
    };
    // A registered parameter, and then none, so that nothing else changes it.
    const auto set = [&](std::uint8_t channel, std::uint8_t which, std::uint8_t value)
                         noexcept EVENFLOW_REALTIME {
        send(channel, 101, 0);
        send(channel, 100, which);
        send(channel, 6, value);
        send(channel, 101, 127);
        send(channel, 100, 127);
    };
    constexpr std::uint8_t bend_range = 0;
    constexpr std::uint8_t zone = 6;
    if (told_zone_ && (!out.mpe || out.mpe->upper != told_zone_->upper)) {
        set(bends_.for_all(), zone, 0);
    }
    bends_.set_zone(out.mpe ? out.mpe->channels : BendChannels::count,
                    out.mpe && out.mpe->upper);
    if (out.mpe) {
        set(bends_.for_all(), zone, out.mpe->channels);
        // That of one of its channels is that of all.
        set(out.mpe->upper ? 14 : 1, bend_range, out.mpe->range);
    }
    told_zone_ = out.mpe;
}

void TrackNotes::note_on(NoteSource source, std::uint8_t pitch, std::uint8_t velocity,
                         std::uint32_t frame, const NoteOutputs& out,
                         double tune, double ticks) noexcept EVENFLOW_REALTIME
{
    if (played_by_[pitch] != 0) {
        send_off(pitch, frame, out);
    }
    played_by_[pitch] = static_cast<std::uint8_t>(played_by_[pitch] | bit_of(source));
    const std::optional<NoteVoices::Place> voice =
        out.voices != nullptr ? out.voices->note_on(bit_of(source), pitch, velocity, frame, tune)
                              : std::nullopt;
    if (!send_on(pitch, velocity, frame, voice, tune, ticks, out)) {
        played_by_[pitch] = 0; // left out whole: its end goes nowhere either
        if (out.voices != nullptr) {
            out.voices->end_pitch(pitch, frame);
        }
    }
}

void TrackNotes::note_off(NoteSource source, std::uint8_t pitch, std::uint32_t frame,
                          const NoteOutputs& out, std::uint8_t release) noexcept EVENFLOW_REALTIME
{
    if ((played_by_[pitch] & bit_of(source)) == 0) {
        return;
    }
    played_by_[pitch] = static_cast<std::uint8_t>(played_by_[pitch] & ~bit_of(source));
    if (out.voices != nullptr) {
        out.voices->note_off(bit_of(source), pitch, frame, release);
    }
    if (played_by_[pitch] == 0) {
        send_off(pitch, frame, out, release);
    }
}

void TrackNotes::control(NoteSource source, const MidiMessage& message, std::uint32_t frame,
                         const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    // Of a note that the source does not play it is nobody's.
    if (message.is_note_expression() && (played_by_[message.data1] & bit_of(source)) == 0) {
        return;
    }
    if (message.is_note_expression() && out.voices != nullptr) {
        out.voices->express(bit_of(source), message.note_expression(), frame);
    }
    const auto moved = [source](bool from_rest) noexcept {
        return from_rest ? bit_of(source) : std::uint8_t{0};
    };
    if (message.is_pitch_bend()) {
        bent_by_ =
            moved(message != MidiMessage::pitch_bend(message.channel(), MidiMessage::no_bend));
    } else if (message.is_channel_pressure()) {
        pressed_by_ = moved(message.data1 != 0);
    } else if (message.is_control_change() && message.data1 == MidiMessage::sustain_pedal) {
        pedal_by_ = moved(message.data2 != 0); // half-way down is something to a synthesizer
    } else if (message.is_control_change() && message.data1 == MidiMessage::reset_controllers) {
        bent_by_ = 0;
        pressed_by_ = 0;
        pedal_by_ = 0;
    }
    if (sent_to_.instruments) {
        for (const TrackVoices& each : out.pitch_gates) {
            if (!each.behind_effects) {
                each.control(message, frame);
            }
        }
        for (const TrackInstrument& each : out.instruments_near(*sent_to_.instruments)) {
            if (each.track == *sent_to_.instruments && each.plays()) {
                each.control(message.on_channel(sent_to_.channel), frame);
            }
        }
    } else if (MidiBuffer* const port = port_of(out)) {
        const auto send = [&](const MidiMessage& each) noexcept EVENFLOW_REALTIME {
            port->push(frame, each, static_cast<std::uint32_t>(sent_to_.source));
        };
        if (message.is_note_expression() && out.mpe) {
            const NoteExpression now = message.note_expression();
            if (now.kind == NoteExpressionKind::bend) {
                bends_.bend_note(now.pitch, now.value, *out.own_channels(), send);
            } else {
                bends_.press(now.pitch, now, send);
            }
        } else if (message.is_note_expression()) {
            // As an ordinary keyboard would say it, which has only this.
            if (message.expression_kind == NoteExpressionKind::pressure && at_port_[message.data1]) {
                const BendChannels::Place* const its = bends_.find(message.data1);
                const auto key = its != nullptr
                                     ? *its
                                     : BendChannels::Place{sent_to_.channel, message.data1};
                send({static_cast<std::uint8_t>(0xA0U | key.channel), key.pitch, message.data2});
            }
        } else if (!out.own_channels()) {
            send(message.on_channel(sent_to_.channel));
        } else if (message.is_pitch_bend() && !out.mpe) { // MPE has one of the zone's
            bends_.bend_all(message.bend(), send);
        } else {
            send(message.on_channel(bends_.for_all()));
        }
    }
    if (out.tape != nullptr) {
        out.tape->control(message, frame);
    }
}

void TrackNotes::rest_controllers_of(NoteSource source, const NoteOutputs& out) noexcept
    EVENFLOW_REALTIME
{
    if (bent_by_ == bit_of(source)) {
        control(source, MidiMessage::pitch_bend(0, MidiMessage::no_bend), 0, out);
    }
    if (pressed_by_ == bit_of(source)) {
        control(source, MidiMessage::channel_pressure(0, 0), 0, out);
    }
    if (pedal_by_ == bit_of(source)) {
        control(source, MidiMessage::control_change(0, MidiMessage::sustain_pedal, 0), 0, out);
    }
}

void TrackNotes::end_all_of(NoteSource source, const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    for (std::uint8_t pitch = 0; pitch < pitches; ++pitch) {
        note_off(source, pitch, 0, out);
    }
}

void TrackNotes::end_all(const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    for (std::uint8_t pitch = 0; pitch < pitches; ++pitch) {
        if (played_by_[pitch] != 0) {
            played_by_[pitch] = 0;
            send_off(pitch, 0, out);
        }
    }
    if (out.voices != nullptr) {
        out.voices->end_all(0);
    }
    rest_controllers_of(NoteSource::clips, out);
    rest_controllers_of(NoteSource::input, out);
}

bool TrackNotes::send_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                         std::optional<NoteVoices::Place> voice, double tune, double ticks,
                         const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    if (sent_to_.instruments) {
        bool taken = false;
        bool refused = false;
        for (const TrackVoices& each : out.pitch_gates) {
            if (each.behind_effects) {
                continue;
            }
            if (const std::uint8_t passed = velocity_past(each.through, pitch, velocity)) {
                each.note_on(pitch, passed, frame, voice.value_or(NoteVoices::Place{}));
                taken = true;
            }
        }
        for (const TrackInstrument& each : out.instruments_near(*sent_to_.instruments)) {
            if (each.track != *sent_to_.instruments || !each.plays()) {
                continue;
            }
            if (const std::uint8_t passed = velocity_past(each.through, pitch, velocity)) {
                const bool took =
                    each.note_on(sent_to_.source, sent_to_.channel, pitch, passed, frame, voice,
                                 voice ? voice->tune : 0.0, ticks);
                taken = taken || took;
                refused = refused || !took;
            }
        }
        if (refused && !taken) {
            return false;
        }
    } else {
        start_at_port(pitch, velocity, frame, tune, out);
    }
    if (out.tape != nullptr) {
        out.tape->note_on(pitch, velocity, frame, voice.value_or(NoteVoices::Place{.tune = tune}),
                          ticks);
    }
    return true;
}

MidiBuffer* TrackNotes::port_of(const NoteOutputs& out) const noexcept EVENFLOW_REALTIME
{
    return sent_to_.port >= 0 && static_cast<std::size_t>(sent_to_.port) < out.ports.size()
               ? out.ports[static_cast<std::size_t>(sent_to_.port)]
               : nullptr;
}

void TrackNotes::start_at_port(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                               double tune, const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    MidiBuffer* const port = port_of(out);
    if (port == nullptr || (out.tuning != nullptr && !out.tuning->plays(pitch))) {
        return;
    }
    const auto send = [&](const MidiMessage& message) noexcept EVENFLOW_REALTIME {
        port->push(frame, message, static_cast<std::uint32_t>(sent_to_.source));
    };
    BendChannels::Place to{.channel = sent_to_.channel, .pitch = pitch};
    if (const std::optional<double> range = out.own_channels()) {
        if (bends_.full()) {
            end_at_port(static_cast<std::uint8_t>(bends_.oldest()), frame, out);
        }
        to = bends_.start(pitch,
                          pitch + tune + (out.tuning != nullptr ? out.tuning->offset(pitch) : 0.0),
                          *range, send);
    } else {
        bends_.leave(send);
    }
    at_port_.set(pitch);
    send(MidiMessage::note_on(to.channel, to.pitch, velocity));
}

void TrackNotes::end_at_port(std::uint8_t pitch, std::uint32_t frame,
                             const NoteOutputs& out,
                             std::uint8_t release) noexcept EVENFLOW_REALTIME
{
    BendChannels::Place from{.channel = sent_to_.channel, .pitch = pitch};
    if (const BendChannels::Place* const found = bends_.find(pitch)) {
        from = *found;
        bends_.end(pitch);
    }
    if (MidiBuffer* const port = port_of(out); port != nullptr && at_port_[pitch]) {
        port->push(frame, MidiMessage::note_off(from.channel, from.pitch, release),
                   static_cast<std::uint32_t>(sent_to_.source));
    }
    at_port_.reset(pitch);
}

void TrackNotes::send_off(std::uint8_t pitch, std::uint32_t frame, const NoteOutputs& out,
                          std::uint8_t release) noexcept EVENFLOW_REALTIME
{
    if (sent_to_.instruments) {
        // To all: the zones may have changed since it started, and one that did not get its
        // start does nothing (STK-23).
        for (const TrackInstrument& each : out.instruments_near(*sent_to_.instruments)) {
            if (each.track == *sent_to_.instruments) {
                each.note_off(sent_to_.source, sent_to_.channel, pitch, frame, release);
            }
        }
        for (const TrackVoices& each : out.pitch_gates) {
            if (!each.behind_effects) {
                each.note_off(pitch, frame);
            }
        }
    } else {
        end_at_port(pitch, frame, out, release);
    }
    if (out.tape != nullptr) {
        out.tape->note_off(pitch, frame, release);
    }
}

// ---- NotePreviews -------------------------------------------------------------

void NotePreviews::play(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frames) noexcept
    EVENFLOW_REALTIME
{
    if (pitch > MidiNote::max_pitch || velocity == 0) {
        return;
    }
    waiting_[pitch] = std::min(velocity, MidiNote::max_velocity);
    length_[pitch] = std::clamp<std::uint32_t>(frames, 1, not_sounding - 1);
    any_waiting_ = true;
}

void NotePreviews::start(TrackNotes& notes, const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    if (!any_waiting_) {
        return;
    }
    any_waiting_ = false;
    for (std::uint8_t pitch = 0; pitch < pitches; ++pitch) {
        if (waiting_[pitch] != 0) {
            notes.note_on(NoteSource::preview, pitch, waiting_[pitch], 0, out);
            waiting_[pitch] = 0;
            ends_at_[pitch] = length_[pitch];
        }
    }
    next_end_ = *std::ranges::min_element(ends_at_);
}

void NotePreviews::end_up_to(std::uint32_t frame, TrackNotes& notes, const NoteOutputs& out) noexcept
    EVENFLOW_REALTIME
{
    while (next_end_ != not_sounding && next_end_ <= frame) {
        for (std::uint8_t pitch = 0; pitch < pitches; ++pitch) {
            if (ends_at_[pitch] == next_end_) {
                notes.note_off(NoteSource::preview, pitch, next_end_, out);
                ends_at_[pitch] = not_sounding;
            }
        }
        next_end_ = *std::ranges::min_element(ends_at_);
    }
}

void NotePreviews::end_block(std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    if (next_end_ == not_sounding) {
        return;
    }
    for (std::uint32_t& end : ends_at_) {
        if (end != not_sounding) {
            end -= frames;
        }
    }
    next_end_ -= frames;
}

// ---- LiveNotes ----------------------------------------------------------------

const LiveMidiEvent* LiveNotes::next_up_to(std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    while (!events_.empty() && events_.front().frame <= frame) {
        const LiveMidiEvent& event = events_.front();
        events_ = events_.subspan(1);
        const MidiMessage& message = event.message;
        const bool note = (message.is_note() || message.is_note_expression())
                          && message.data1 <= MidiNote::max_pitch;
        if ((note || message.is_controller()) && heard_.hears(event)) {
            return &event;
        }
    }
    return nullptr;
}

// ---- BlockNotes ---------------------------------------------------------------

BlockNotes::BlockNotes(TrackNotes& notes, NotePreviews& previews, const LiveNotes& live,
                       std::span<const LiveMidiEvent> made, const MidiDestination& to, const NoteOutputs& out, bool clips_rest,
                       WaitingNotes& waiting) noexcept EVENFLOW_REALTIME
    : notes_(notes),
      previews_(previews),
      live_(live),
      made_(made),
      out_(out),
      clips_rest_(clips_rest),
      waiting_(waiting)
{
    notes_.begin_block(to, out_);
    if (clips_rest_) {
        waiting_.clear();
        notes_.end_all_of(NoteSource::clips, out_);
        notes_.rest_controllers_of(NoteSource::clips, out_);
    }
    previews_.start(notes_, out_);
}

bool BlockNotes::waits(const MidiMessage& message, std::uint32_t frame,
                       double ticks) noexcept EVENFLOW_REALTIME
{
    if (clips_rest_ || !waiting_.holds()) {
        return false;
    }
    waiting_.add(message, frame, ticks,
                 [this](const MidiMessage& oldest, std::uint32_t now, double its) noexcept
                 EVENFLOW_REALTIME { leave(oldest, now, its); });
    return true;
}

void BlockNotes::note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                         double ticks) noexcept EVENFLOW_REALTIME
{
    const MidiMessage message = MidiMessage::note_on(0, pitch, velocity);
    if (!waits(message, frame, ticks)) {
        leave(message, frame, ticks);
    }
}

void BlockNotes::note_off(std::uint8_t pitch, std::uint32_t frame,
                          std::uint8_t release) noexcept EVENFLOW_REALTIME
{
    const MidiMessage message = MidiMessage::note_off(0, pitch, release);
    if (!waits(message, frame)) {
        leave(message, frame, 0.0);
    }
}

void BlockNotes::control(const MidiMessage& message, std::uint32_t frame) noexcept
    EVENFLOW_REALTIME
{
    if (!waits(message, frame)) {
        leave(message, frame, 0.0);
    }
}

void BlockNotes::leave(const MidiMessage& message, std::uint32_t frame,
                       double ticks) noexcept EVENFLOW_REALTIME
{
    others_up_to(frame);
    if (!message.is_note()) {
        if (!clips_rest_) {
            notes_.control(NoteSource::clips, message, frame, out_);
        }
    } else if (!message.is_note_on()) {
        notes_.note_off(NoteSource::clips, message.data1, frame, out_, message.data2);
    } else if (!clips_rest_) {
        notes_.note_on(NoteSource::clips, message.data1, message.data2, frame, out_, 0.0, ticks);
    }
}

void BlockNotes::finish(std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    waiting_.leave_until(frames, [this](const MidiMessage& message, std::uint32_t frame,
                                        double ticks) noexcept EVENFLOW_REALTIME {
        leave(message, frame, ticks);
    });
    if (frames == 0) {
        return;
    }
    others_up_to(frames - 1);
    previews_.end_block(frames);
}

void BlockNotes::play(NoteSource source, const LiveMidiEvent& event) noexcept EVENFLOW_REALTIME
{
    previews_.end_up_to(event.frame, notes_, out_);
    const MidiMessage& message = event.message;
    // A note on with no velocity is a note off on the wire.
    if (!message.is_note()) {
        notes_.control(source, message, event.frame, out_);
    } else if (message.is_note_on() && message.data2 != 0) {
        notes_.note_on(source, message.data1, message.data2, event.frame, out_, event.tune,
                       event.ticks);
    } else {
        notes_.note_off(source, message.data1, event.frame, out_,
                        message.is_note_off() ? message.data2 : MidiNote::usual_release);
    }
}

void BlockNotes::made_up_to(std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    while (!made_.empty() && made_.front().frame <= frame) {
        play(NoteSource::made, made_.front());
        made_ = made_.subspan(1);
    }
}

void BlockNotes::others_up_to(std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    while (const LiveMidiEvent* event = live_.next_up_to(frame)) {
        made_up_to(event->frame);
        play(NoteSource::input, *event);
    }
    made_up_to(frame);
    previews_.end_up_to(frame, notes_, out_);
}

} // namespace evenflow::engine
