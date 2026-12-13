// SPDX-License-Identifier: AGPL-3.0-or-later

#include "midi_player.hpp"

#include <algorithm>
#include <limits>

namespace evenflow::engine {
namespace {

// Where the first of `notes` that starts at or after `tick` is.
std::size_t first_note_from(std::span<const MidiNote> notes, Tick tick) noexcept
{
    return static_cast<std::size_t>(std::ranges::lower_bound(notes, tick, {}, &MidiNote::start)
                                    - notes.begin());
}

const MidiClipNode* find_midi_clip(std::span<const MidiClipNode> clips, ClipId id) noexcept
{
    for (const MidiClipNode& clip : clips) {
        if (clip.id == id) {
            return &clip;
        }
    }
    return nullptr;
}

} // namespace

void MidiPlayer::launch(ClipId clip) noexcept EVENFLOW_REALTIME
{
    pending_ = Pending::launch;
    pending_tick_ = std::numeric_limits<Tick>::min();
    pending_clip_ = clip;
    stop_requested_ = false;
}

void MidiPlayer::stop() noexcept EVENFLOW_REALTIME
{
    pending_ = Pending::none;
    stop_requested_ = true;
}

void MidiPlayer::launch_at(ClipId clip, Tick boundary) noexcept EVENFLOW_REALTIME
{
    pending_ = Pending::launch;
    pending_tick_ = boundary;
    pending_clip_ = clip;
}

void MidiPlayer::stop_at(Tick boundary) noexcept EVENFLOW_REALTIME
{
    pending_ = Pending::stop;
    pending_tick_ = boundary;
    pending_clip_ = ClipId{};
}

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

void MidiPlayer::begin_clip(const MidiClipNode& clip, Tick at) noexcept EVENFLOW_REALTIME
{
    playing_ = true;
    clip_ = clip.id;
    anchor_clip_ = clip.start;
    anchor_transport_ = at;
    next_note_ = first_note_from(clip.notes, clip.start);
}

void MidiPlayer::render(const TransportBlock& block, std::span<const MidiClipNode> clips,
                        BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    // A stopped transport halts every clip (TR-2) and drops what waits to
    // launch; a stop or edit asked for since the last block does the same to
    // this track.
    if (!block.playing() || stop_requested_) {
        end_all(0, out);
        playing_ = false;
        pending_ = Pending::none;
        stop_requested_ = false;
        position_ = 0;
        return;
    }

    Tick cursor = block.first_tick();
    const Tick block_end = block.end_tick();
    const MidiClipNode* clip = playing_ ? find_midi_clip(clips, clip_) : nullptr;
    if (playing_ && (clip == nullptr || !clip->active)) {
        // An edit removed the clip, or made it inactive (AUD-46).
        end_all(0, out);
        playing_ = false;
        clip = nullptr;
    }
    if (clip != nullptr) {
        // Where the clip is at the block's first tick, for notes that may have
        // been added or moved since the last block.
        next_note_ = first_note_from(clip->notes, anchor_clip_ + (cursor - anchor_transport_));
    }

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
        Tick segment_end_tick = never;
        if (clip != nullptr) {
            segment_end_tick = anchor_transport_ + (clip->segment_end() - anchor_clip_);
            next = std::min(next, segment_end_tick);
            if (next_note_ < clip->notes.size()
                && clip->notes[next_note_].start < clip->segment_end()) {
                next = std::min(next, anchor_transport_
                                          + (clip->notes[next_note_].start - anchor_clip_));
            }
        }
        if (pending_ != Pending::none) {
            next = std::min(next, pending_tick_);
        }
        next = std::max(next, cursor);
        if (next >= block_end) {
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
        if (clip != nullptr && segment_end_tick <= cursor) {
            end_all(frame, out);
            if (clip->loop && clip->loop_end > clip->loop_begin) {
                anchor_clip_ = clip->loop_begin;
                anchor_transport_ = cursor;
                next_note_ = first_note_from(clip->notes, clip->loop_begin);
            } else {
                playing_ = false;
                clip = nullptr;
            }
        }
        // A launch or stop at its boundary.
        if (pending_ != Pending::none && pending_tick_ <= cursor) {
            const Pending action = pending_;
            const ClipId target = pending_clip_;
            pending_ = Pending::none;
            end_all(frame, out);
            playing_ = false;
            clip = nullptr;
            if (action == Pending::launch) {
                if (const MidiClipNode* launched = find_midi_clip(clips, target);
                    launched != nullptr && launched->active) {
                    begin_clip(*launched, cursor);
                    clip = launched;
                }
            }
        }
        // Notes that start now.
        while (clip != nullptr && next_note_ < clip->notes.size()) {
            const MidiNote& note = clip->notes[next_note_];
            if (note.start >= clip->segment_end()
                || anchor_transport_ + (note.start - anchor_clip_) > cursor) {
                break;
            }
            ++next_note_;
            if (ends_at_[note.pitch] != not_sounding) {
                end_note(note.pitch, frame, out);
            }
            ends_at_[note.pitch] =
                anchor_transport_ + (std::min(note.end(), clip->segment_end()) - anchor_clip_);
            ++sounding_;
            out.note_on(note.pitch, note.velocity, frame);
        }
    }
    position_ = playing_ ? anchor_clip_ + (block_end - anchor_transport_) : 0;
}

} // namespace evenflow::engine
