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
    --sounding_;
    out.note_off(pitch, frame);
}

void MidiPlayer::end_all(std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    for (std::uint8_t pitch = 0; sounding_ > 0 && pitch <= MidiNote::max_pitch; ++pitch) {
        if (ends_at_[pitch] != not_sounding) {
            end_note(pitch, frame, out);
        }
    }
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
    playing_ = true;
    clip_ = id;
    anchor_clip_ = from;
    anchor_transport_ = at;
    position_ = from;
    begin_pass(at - (from - since));
    tell_controllers(clip, from, frame, out); // before its first note
    if (!resumes) {
        return;
    }
    const std::size_t end = first_note_from(clip.notes, from);
    for (std::size_t n = first_note_from(clip.notes, since); n < end; ++n) {
        const MidiNote& note = clip.notes[n];
        const Tick ends = std::min(note.end(), clip.segment_end());
        const std::uint8_t velocity = velocity_of(clip, n);
        if (ends > from && velocity > 0) {
            // Notes of one pitch do not overlap, so none sounds yet.
            ends_at_[note.pitch] = at + (ends - from);
            ++sounding_;
            out.note_on(note.pitch, velocity, frame);
        }
    }
}

void MidiPlayer::stop(std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    end_all(frame, out);
    rest_controllers(frame, out);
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
}

void MidiPlayer::render(const TransportBlock& block, Tick from, Tick to, const MidiClipNode& clip,
                        BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    Tick cursor = from;
    // Looked up anew, for notes that an edit may have added or moved.
    next_note_ = first_note_from(clip.notes, anchor_clip_ + (cursor - anchor_transport_));
    // And its controllers, which it may have moved too.
    tell_controllers(clip, anchor_clip_ + (cursor - anchor_transport_), block.sample_offset(from),
                     out);

    constexpr Tick never = std::numeric_limits<Tick>::max();
    // A loop of one tick in a block of many cannot run for ever.
    for (int steps = 0; steps < (1 << 16); ++steps) {
        // The next thing that happens, each no earlier than the cursor.
        Tick next = never;
        for (std::uint8_t pitch = 0; pitch <= MidiNote::max_pitch && sounding_ > 0; ++pitch) {
            if (ends_at_[pitch] != not_sounding) {
                next = std::min(next, ends_at_[pitch]);
            }
        }
        const Tick segment_end_tick = anchor_transport_ + (clip.segment_end() - anchor_clip_);
        next = std::min(next, segment_end_tick);
        if (next_note_ < clip.notes.size()
            && clip.notes[next_note_].start < clip.segment_end()) {
            next = std::min(next,
                            anchor_transport_ + (clip.notes[next_note_].start - anchor_clip_));
        }
        for (const ControllerCurve& curve : clip.controllers) {
            const std::optional<Tick> change = curve.next_change(controlled_to_);
            if (change && *change < clip.segment_end()) {
                next = std::min(next, anchor_transport_ + (*change - anchor_clip_));
            }
        }
        next = std::max(next, cursor);
        if (next >= to) {
            break;
        }
        cursor = next;
        const std::uint32_t frame = block.sample_offset(cursor);

        // Notes whose end has come; the offs go before anything that starts
        // on the same frame.
        for (std::uint8_t pitch = 0; pitch <= MidiNote::max_pitch && sounding_ > 0; ++pitch) {
            if (ends_at_[pitch] != not_sounding && ends_at_[pitch] <= cursor) {
                end_note(pitch, frame, out);
            }
        }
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
            next_note_ = first_note_from(clip.notes, clip.loop_begin);
        }
        tell_controllers(clip, anchor_clip_ + (cursor - anchor_transport_), frame, out);
        // Notes that start now.
        while (next_note_ < clip.notes.size()) {
            const MidiNote& note = clip.notes[next_note_];
            if (note.start >= clip.segment_end()
                || anchor_transport_ + (note.start - anchor_clip_) > cursor) {
                break;
            }
            const std::uint8_t velocity = velocity_of(clip, next_note_);
            ++next_note_;
            if (velocity == 0) {
                continue;
            }
            if (ends_at_[note.pitch] != not_sounding) {
                end_note(note.pitch, frame, out);
            }
            ends_at_[note.pitch] =
                anchor_transport_ + (std::min(note.end(), clip.segment_end()) - anchor_clip_);
            ++sounding_;
            out.note_on(note.pitch, velocity, frame);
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
