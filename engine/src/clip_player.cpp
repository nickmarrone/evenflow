// SPDX-License-Identifier: AGPL-3.0-or-later

#include "clip_player.hpp"

#include "timeline_runs.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

const ClipNode* find_clip(std::span<const ClipNode> clips, ClipId id) noexcept EVENFLOW_REALTIME
{
    for (const ClipNode& clip : clips) {
        if (clip.id == id) {
            return &clip;
        }
    }
    return nullptr;
}

const ClipNode* find_active(std::span<const ClipNode> clips, ClipId id) noexcept EVENFLOW_REALTIME
{
    const ClipNode* const clip = find_clip(clips, id);
    return clip != nullptr && clip->active ? clip : nullptr;
}

const ClipNode* find_clip(const TrackClips& clips, ClipId id) noexcept EVENFLOW_REALTIME
{
    const ClipNode* const clip = find_clip(clips.grid, id);
    return clip == nullptr && clips.timeline != nullptr ? clips.timeline->find(id) : clip;
}

void ClipPlayer::begin_block() noexcept EVENFLOW_REALTIME
{
    change_count_ = 0;
    next_change_ = 0;
    rendered_ = 0;
    nudged_.reset();
    since_.reset();
    const std::optional<ClipId> clip = playing();
    reached_ = clip ? std::optional(Reached{.clip = *clip, .place = place()}) : std::nullopt;
}

void ClipPlayer::get_ready(const std::optional<Ahead>& ahead, std::size_t place) noexcept
    EVENFLOW_REALTIME
{
    ahead_[place] = ahead;
    const ClipId prepared = audio_.prepared(place);
    if ((ahead ? ahead->clip : ClipId{}) != prepared
        && std::ranges::none_of(changes(), [&](const Change& change) noexcept {
               return change.starts && change.clip == prepared;
           })) {
        audio_.drop_prepared(place);
    }
}

void ClipPlayer::nothing_ahead() noexcept EVENFLOW_REALTIME
{
    ahead_ = {};
    audio_.drop_prepared();
}

bool ClipPlayer::follow(const TrackClips& clips, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    const auto still_there = [&](ClipId id) noexcept EVENFLOW_REALTIME {
        const ClipNode* const clip = find_clip(clips, id);
        return clip != nullptr && clip->active ? clip : nullptr;
    };
    for (std::size_t place = 0; place < AudioPlayer::most_prepared; ++place) {
        // Whether it is still to start the next block sees.
        const ClipId prepared = audio_.prepared(place);
        const ClipNode* const next =
            prepared != ClipId{} ? still_there(prepared) : nullptr;
        const auto* const next_audio =
            next != nullptr ? std::get_if<AudioClipNode>(&next->content) : nullptr;
        if (next_audio != nullptr) {
            audio_.follow_prepared(place, *next_audio);
        } else {
            audio_.drop_prepared(place);
        }
    }
    const std::optional<ClipId> clip = playing();
    if (!clip) {
        return true;
    }
    const ClipNode* const now = still_there(*clip);
    if (now == nullptr) {
        return false;
    }
    if (const auto* const audio = std::get_if<AudioClipNode>(&now->content)) {
        audio_.set_level(now->level_at(velocity_));
        audio_.follow(*audio, fade_frames);
    }
    return true;
}

void ClipPlayer::fade_out(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    audio_.stop(fade_frames);
    nothing_ahead();
    begin_block();
}

void ClipPlayer::render_midi(const TransportBlock& block, const TrackClips& clips,
                              BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    const auto notes_of = [&](ClipId id) noexcept EVENFLOW_REALTIME {
        const ClipNode* const clip = find_clip(clips, id);
        return clip != nullptr ? std::get_if<MidiClipNode>(&clip->content) : nullptr;
    };
    const auto play = [&](Tick from, Tick to) noexcept EVENFLOW_REALTIME {
        const ClipNode* const clip =
            midi_.is_playing() ? find_clip(clips, midi_.playing_clip()) : nullptr;
        const MidiClipNode* const notes =
            clip != nullptr ? std::get_if<MidiClipNode>(&clip->content) : nullptr;
        if (notes != nullptr) {
            midi_.set_level(clip->level_at(velocity_));
            midi_.render(block, from, to, *notes, out);
        }
    };
    const auto start = [&](ClipId id, Tick at, std::uint32_t frame, const Into& into) noexcept
        EVENFLOW_REALTIME {
            if (const MidiClipNode* const notes = notes_of(id)) {
                midi_.start(id, *notes, at, frame, out,
                            static_cast<Tick>(std::llround(into.ticks)), into.resumes);
            }
        };
    Tick from = block.first_tick();
    if (!block.playing() || block.halts()) {
        jumps_ = 0;
    } else if (goes_on_at_ && *goes_on_at_ != from) {
        ++jumps_;
    }
    goes_on_at_ = block.playing() ? std::optional(block.end_tick()) : std::nullopt;
    midi_.set_jumps(jumps_);
    if (nudged_ && midi_.is_playing()) {
        start(midi_.playing_clip(), from, 0, *nudged_);
        nudged_.reset();
    }
    for (; next_change_ < change_count_; ++next_change_) {
        // Up to it as before, then from its tick on as it leaves the track (GRID-2).
        const Change& change = changes_[next_change_];
        play(from, change.tick);
        if (change.starts) {
            velocity_ = change.velocity;
            start(change.clip, change.tick, change.frame, change.into);
        } else {
            midi_.stop(change.frame, out);
        }
        from = change.tick;
    }
    play(from, block.end_tick());
}

void ClipPlayer::render_audio(const TrackClips& clips, double* left, double* right,
                               std::size_t frames, std::size_t fade_frames, const Pace& pace,
                               std::size_t next_frames) noexcept EVENFLOW_REALTIME
{
    const auto audio_of = [&](ClipId id) noexcept EVENFLOW_REALTIME {
        const ClipNode* const clip = find_clip(clips, id);
        return clip != nullptr ? std::get_if<AudioClipNode>(&clip->content) : nullptr;
    };
    if (nudged_ && audio_.playing().audio != nullptr) {
        const ClipId id = audio_.playing().clip;
        if (const AudioClipNode* const audio = audio_of(id)) {
            audio_.start(id, *audio, fade_frames, *nudged_);
        }
        nudged_.reset();
    }
    if (since_) {
        audio_.set_since(*since_, fade_frames);
        since_.reset();
    }
    std::size_t done = 0;
    for (; next_change_ < change_count_ && changes_[next_change_].frame < rendered_ + frames;
         ++next_change_) {
        // Up to it as before, then from its sample on as it leaves the track (GRID-2).
        const Change& change = changes_[next_change_];
        const std::size_t before = change.frame - rendered_ - done;
        audio_.render(left + done, right + done, before, fade_frames, pace.further(done));
        done += before;
        if (!change.starts) {
            audio_.stop(fade_frames);
        } else if (const AudioClipNode* const audio = audio_of(change.clip)) {
            velocity_ = change.velocity;
            audio_.set_level(find_clip(clips, change.clip)->level_at(velocity_));
            audio_.start(change.clip, *audio, fade_frames, change.into, change.over);
        }
    }
    audio_.render(left + done, right + done, frames - done, fade_frames,
                  pace.further(done));
    rendered_ += frames;
    audio_.feed_ahead(std::max(frames, next_frames), pace.later(frames));
    for (std::size_t place = 0; place < ahead_.size(); ++place) {
        if (!ahead_[place]) {
            continue;
        }
        const Ahead& ahead = *ahead_[place];
        if (const AudioClipNode* const audio = audio_of(ahead.clip)) {
            audio_.prepare(place, ahead.clip, *audio, frames, ahead.lead,
                           ahead.pace ? *ahead.pace : pace.later(frames + ahead.lead), ahead.into);
        }
    }
}

std::optional<ClipId> ClipPlayer::playing() const noexcept EVENFLOW_REALTIME
{
    if (audio_.playing().audio != nullptr) {
        return audio_.playing().clip;
    }
    return midi_.is_playing() ? std::optional(midi_.playing_clip()) : std::nullopt;
}

double ClipPlayer::progress(const TrackClips& clips) const noexcept EVENFLOW_REALTIME
{
    const std::optional<ClipId> playing_now = playing();
    const ClipNode* const clip = playing_now ? find_clip(clips, *playing_now) : nullptr;
    if (clip == nullptr) {
        return 0.0;
    }
    if (const auto* const audio = std::get_if<AudioClipNode>(&clip->content)) {
        return audio_.progress(*audio);
    }
    const auto* const notes = std::get_if<MidiClipNode>(&clip->content);
    return notes != nullptr ? midi_.progress(*notes) : 0.0;
}

} // namespace evenflow::engine
