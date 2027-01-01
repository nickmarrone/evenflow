// SPDX-License-Identifier: AGPL-3.0-or-later

#include "midi_player.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace evenflow::engine {
namespace {

// Where the first of `notes` that starts at or after `tick` is.
std::size_t first_note_from(std::span<const MidiNote> notes, Tick tick) noexcept
{
    return static_cast<std::size_t>(std::ranges::lower_bound(notes, tick, {}, &MidiNote::start)
                                    - notes.begin());
}

} // namespace

void MidiPlayer::end_note(std::uint8_t pitch, std::uint32_t frame, BlockNotes& out) noexcept
    EVENFLOW_REALTIME
{
    ends_at_[pitch] = not_sounding;
    sounding_.remove(pitch);
    if (expressive_.has(pitch)) {
        expressions_[pitch] = {};
        expressive_.remove(pitch);
    }
    out.note_off(pitch, frame, releases_[pitch]);
}

void MidiPlayer::end_all(std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    sounding_.for_each([&](std::uint8_t pitch) noexcept EVENFLOW_REALTIME {
        end_note(pitch, frame, out);
    });
}

void MidiPlayer::tell_controllers(const MidiClipNode& clip, Tick place, std::uint32_t frame,
                                  BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    controlled_to_ = place;
    if (out.clips_rest()) {
        told_ = make_none_told(); // it says them anew once it is heard again
        return;
    }
    for (const ControllerCurve& curve : clip.controllers) {
        const int value = curve.value_at(place);
        std::int16_t& told = told_[curve.controller.place()];
        if (told != value) {
            told = static_cast<std::int16_t>(value);
            out.control(curve.controller.message(value), frame);
        }
    }
}

void MidiPlayer::rest_controllers(std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    constexpr MidiController resting[] = {
        {.kind = MidiController::Kind::pitch_bend},
        {.kind = MidiController::Kind::channel_pressure},
        {.kind = MidiController::Kind::control_change, .number = MidiMessage::sustain_pedal}};
    for (const MidiController& each : resting) {
        const std::int16_t told = told_[each.place()];
        if (told != not_told && told != 0) {
            out.control(each.message(0), frame);
        }
    }
    told_ = make_none_told();
}

void MidiPlayer::begin_pass(Tick began) noexcept EVENFLOW_REALTIME
{
    pass_ = ClipPass{.clip = static_cast<std::uint64_t>(clip_), .began = began, .jumps = jumps_}
                .place();
}

std::uint8_t MidiPlayer::velocity_of(const MidiClipNode& clip, std::size_t n) const noexcept
    EVENFLOW_REALTIME
{
    int velocity = clip.notes[n].velocity;
    if (!clip.odds.empty()) {
        if (!plays(clip.odds[n], pass_)) {
            return 0;
        }
        velocity = std::min<int>(velocity + velocity_drawn(clip.odds[n], pass_),
                                 MidiNote::max_velocity);
    }
    return static_cast<std::uint8_t>(std::max(std::lround(velocity * level_), 1L));
}

void MidiPlayer::start(ClipId id, const MidiClipNode& clip, Tick at, std::uint32_t frame,
                       BlockNotes& out, Tick into, bool resumes) noexcept EVENFLOW_REALTIME
{
    Tick from = clip.start + into;
    Tick since = clip.start; // of the pass it is in
    if (from >= clip.segment_end() && into > 0) {
        if (!clip.goes_round()) {
            stop(frame, out); // it would be over
            return;
        }
        from = clip.loop_begin + (from - clip.loop_begin) % (clip.segment_end() - clip.loop_begin);
        since = clip.loop_begin;
    }
    end_all(frame, out);
    rest_controllers(frame, out);
    waits_ = 0;
    playing_ = true;
    clip_ = id;
    anchor_clip_ = from;
    anchor_transport_ = at;
    position_ = from;
    begin_pass(at - (from - since));
    tell_controllers(clip, from, frame, out); // before its first note
    // With a groove also those that start before, and are heard after it.
    const Tick to = clip.reach > 0 ? from + clip.reach + 1 : from;
    const std::size_t end = first_note_from(clip.notes, to);
    for (std::size_t n = first_note_from(clip.notes, resumes ? since
                                                             : std::max(since, from - clip.reach));
         n < end; ++n) {
        settle(clip, n, from, resumes, at, frame, out);
    }
    settled_to_ = to;
}

void MidiPlayer::sound(const MidiClipNode& clip, const Waiting& due, Tick cursor,
                       std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    if (ends_at_[due.pitch] != not_sounding) {
        end_note(due.pitch, frame, out);
    }
    ends_at_[due.pitch] = due.ends;
    releases_[due.pitch] = due.release;
    sounding_.add(due.pitch);
    out.note_on(due.pitch, due.velocity, frame, static_cast<double>(due.ends - due.at));
    if (due.starts == no_curves) {
        return;
    }
    Expression& its = expressions_[due.pitch];
    its = {.starts = due.starts, .origin = due.origin, .told_to = cursor - due.origin};
    expressive_.add(due.pitch);
    if (const NoteCurves* const curves = curves_of(clip, due.pitch)) {
        // What it starts with, also in the middle (MPE-8).
        for (const NoteExpressionKind kind :
             {NoteExpressionKind::bend, NoteExpressionKind::pressure, NoteExpressionKind::slide}) {
            if (const double value = curves->value_at(kind, its.told_to); value != neutral(kind)) {
                out.control(MidiMessage::note_expression(0, {kind, due.pitch, value}), frame);
            }
        }
    }
    find_steps(clip, due.pitch);
}

const NoteCurves* MidiPlayer::curves_of(const MidiClipNode& clip, std::uint8_t pitch) noexcept
    EVENFLOW_REALTIME
{
    const Tick starts = expressions_[pitch].starts;
    const std::size_t note = expressions_[pitch].note;
    if (note < clip.notes.size() && clip.notes[note].start == starts
        && clip.notes[note].pitch == pitch) {
        return &clip.notes[note].curves;
    }
    for (std::size_t n = first_note_from(clip.notes, starts);
         n < clip.notes.size() && clip.notes[n].start == starts; ++n) {
        if (clip.notes[n].pitch == pitch) {
            expressions_[pitch].note = n;
            return &clip.notes[n].curves;
        }
    }
    return nullptr;
}

void MidiPlayer::find_steps(const MidiClipNode& clip, std::uint8_t pitch) noexcept
    EVENFLOW_REALTIME
{
    Expression& its = expressions_[pitch];
    its.next = its.end = nullptr;
    if (const NoteCurves* const curves = curves_of(clip, pitch)) {
        const std::span<const NoteCurves::Step> steps = curves->steps();
        its.end = steps.data() + steps.size();
        const bool stands = its.step <= steps.size()
                            && (its.step == 0 || steps[its.step - 1].tick <= its.told_to)
                            && (its.step == steps.size() || steps[its.step].tick > its.told_to);
        if (!stands) { // it is another note, or was edited
            its.step = static_cast<std::size_t>(
                std::ranges::upper_bound(steps, its.told_to, {}, &NoteCurves::Step::tick)
                - steps.begin());
        }
        its.next = steps.data() + its.step;
    }
}

void MidiPlayer::tell_expression(Tick cursor, std::uint32_t frame,
                                 BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    expressive_.for_each([&](std::uint8_t pitch) noexcept EVENFLOW_REALTIME {
        Expression& its = expressions_[pitch];
        const Tick place = cursor - its.origin;
        if (place <= its.told_to || its.end == nullptr) {
            return;
        }
        for (; its.next != its.end && its.next->tick <= place; ++its.next, ++its.step) {
            out.control(MidiMessage::note_expression(
                            0, {its.next->kind, pitch, its.next->value}), frame);
        }
        its.told_to = place;
    });
}

std::optional<Tick> MidiPlayer::next_expression() const noexcept EVENFLOW_REALTIME
{
    std::optional<Tick> next;
    expressive_.for_each([&](std::uint8_t pitch) noexcept EVENFLOW_REALTIME {
        const Expression& its = expressions_[pitch];
        if (its.next != its.end) {
            const Tick at = its.origin + its.next->tick;
            next = std::min(next.value_or(at), at);
        }
    });
    return next;
}

void MidiPlayer::settle(const MidiClipNode& clip, std::size_t n, Tick from, bool resumes,
                        Tick cursor, std::uint32_t frame, BlockNotes& out) noexcept
    EVENFLOW_REALTIME
{
    const MidiNote& note = clip.notes[n];
    const std::uint8_t velocity = velocity_of(clip, n);
    if (velocity == 0 || note.start >= clip.segment_end()) {
        return;
    }
    Tick at = note.start;
    if (!clip.moves.empty()) {
        at += static_cast<Tick>(
            std::llround(ticks_moved(clip.moves[n], pass_, groove_amount_)));
        if (at >= clip.segment_end()) {
            at = note.start; // it stays in its clip (GRV-7)
        }
    }
    // One that is moved ahead of where it plays from sounds there.
    at = note.start >= from ? std::max(at, from) : at;
    const Tick end = std::min(at + note.length, clip.segment_end());
    if (at < from && (!resumes || end <= from)) {
        return;
    }
    const auto on_transport = [this](Tick place) noexcept EVENFLOW_REALTIME {
        return anchor_transport_ + (place - anchor_clip_);
    };
    Waiting due{.at = on_transport(at),
                .ends = on_transport(end),
                .pitch = note.pitch,
                .velocity = velocity,
                .release = note.release};
    if (!note.curves.none()) {
        due.starts = note.start;
        due.origin = due.at;
    }
    if (due.at <= cursor || waits_ == waiting_.size()) {
        due.origin = std::min(due.origin, cursor); // one for which there is no room to wait
        due.at = std::min(due.at, cursor);
        due.ends = std::max(due.ends, cursor + 1);
        sound(clip, due, cursor, frame, out);
    } else {
        waiting_[waits_++] = due;
    }
}

void MidiPlayer::stop(std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    end_all(frame, out);
    rest_controllers(frame, out);
    waits_ = 0;
    playing_ = false;
    position_ = 0;
}

void MidiPlayer::move(Tick ticks) noexcept EVENFLOW_REALTIME
{
    anchor_transport_ += ticks;
    for (Tick& end : ends_at_) {
        if (end != not_sounding) {
            end += ticks;
        }
    }
    for (Expression& its : expressions_) {
        its.origin += ticks;
    }
    for (std::size_t n = 0; n < waits_; ++n) {
        waiting_[n].at += ticks;
        waiting_[n].ends += ticks;
        waiting_[n].origin += ticks;
    }
}

void MidiPlayer::render(const TransportBlock& block, Tick from, Tick to, const MidiClipNode& clip,
                        BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    Tick cursor = from;
    // Looked up anew, for notes that an edit may have added or moved.
    next_note_ = first_note_from(
        clip.notes, std::max(settled_to_, anchor_clip_ + (cursor - anchor_transport_)));
    // And its controllers, which it may have moved too.
    tell_controllers(clip, anchor_clip_ + (cursor - anchor_transport_), block.sample_offset(from),
                     out);

    expressive_.for_each([&](std::uint8_t pitch) noexcept EVENFLOW_REALTIME {
        find_steps(clip, pitch);
    });

    constexpr Tick never = std::numeric_limits<Tick>::max();
    // A loop of one tick in a block of many cannot run for ever.
    for (int steps = 0; steps < (1 << 16); ++steps) {
        // The next thing that happens, each no earlier than the cursor.
        Tick next = never;
        sounding_.for_each([&](std::uint8_t pitch) noexcept EVENFLOW_REALTIME {
            next = std::min(next, ends_at_[pitch]);
        });
        const Tick segment_end_tick = anchor_transport_ + (clip.segment_end() - anchor_clip_);
        next = std::min(next, segment_end_tick);
        for (std::size_t n = 0; n < waits_; ++n) {
            next = std::min(next, waiting_[n].at);
        }
        if (next_note_ < clip.notes.size()
            && clip.notes[next_note_].start < clip.segment_end()) {
            next = std::min(next, anchor_transport_
                                      + (clip.notes[next_note_].start - clip.reach - anchor_clip_));
        }
        for (const ControllerCurve& curve : clip.controllers) {
            const std::optional<Tick> change = curve.next_change(controlled_to_);
            if (change && *change < clip.segment_end()) {
                next = std::min(next, anchor_transport_ + (*change - anchor_clip_));
            }
        }
        if (const std::optional<Tick> change = next_expression()) {
            next = std::min(next, *change);
        }
        next = std::max(next, cursor);
        if (next >= to) {
            break;
        }
        cursor = next;
        const std::uint32_t frame = block.sample_offset(cursor);

        // Notes whose end has come; the offs go before anything that starts
        // on the same frame.
        sounding_.for_each([&](std::uint8_t pitch) noexcept EVENFLOW_REALTIME {
            if (ends_at_[pitch] <= cursor) {
                end_note(pitch, frame, out);
            }
        });
        // The end of what plays: loop back, or stop. A note that runs on is
        // ended with it (MID-11): its length was capped at this tick.
        if (segment_end_tick <= cursor) {
            if (!clip.goes_round()) {
                stop(frame, out);
                return;
            }
            end_all(frame, out);
            anchor_clip_ = clip.loop_begin;
            anchor_transport_ = cursor;
            begin_pass(cursor);
            settled_to_ = clip.loop_begin;
            next_note_ = first_note_from(clip.notes, settled_to_);
            waits_ = 0;
        }
        tell_controllers(clip, anchor_clip_ + (cursor - anchor_transport_), frame, out);
        tell_expression(cursor, frame, out);
        // Notes that are heard now.
        for (std::size_t n = 0; n < waits_;) {
            if (waiting_[n].at > cursor) {
                ++n;
                continue;
            }
            const Waiting due = waiting_[n];
            waiting_[n] = waiting_[--waits_];
            sound(clip, due, cursor, frame, out);
        }
        const Tick place = anchor_clip_ + (cursor - anchor_transport_);
        while (next_note_ < clip.notes.size()) {
            const Tick start = clip.notes[next_note_].start;
            if (start >= clip.segment_end() || start - clip.reach > place) {
                break;
            }
            // Before this block nothing can be put, so it is as if it played from here.
            settle(clip, next_note_++, std::min(place, start), false, cursor, frame, out);
            settled_to_ = start + 1;
        }
    }
    position_ = anchor_clip_ + (to - anchor_transport_);
}

double MidiPlayer::progress(const MidiClipNode& clip) const noexcept EVENFLOW_REALTIME
{
    const Tick length = clip.segment_end() - clip.start;
    return length > 0 ? std::clamp(static_cast<double>(position_ - clip.start)
                                       / static_cast<double>(length),
                                   0.0, 1.0)
                      : 1.0;
}

} // namespace evenflow::engine
