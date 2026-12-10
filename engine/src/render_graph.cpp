// SPDX-License-Identifier: AGPL-3.0-or-later

#include "render_graph.hpp"

#include <algorithm>

namespace evenflow::engine {
namespace {

// Adds the voice's next `frames` frames to `left` and `right`, and silences
// it once its audio or its fade has run out.
void render_voice(Voice& voice, double* left, double* right, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    if (voice.audio == nullptr) {
        return;
    }
    const AudioData& audio = *voice.audio;
    const float* source_left = audio.channel(0).data() + voice.position;
    // A mono source plays equally on both sides (TRK-4).
    const float* source_right = audio.channel(audio.channel_count() - 1).data() + voice.position;
    std::size_t count = std::min(frames, audio.frames() - voice.position);

    if (voice.fade_length == 0) {
        for (std::size_t n = 0; n < count; ++n) {
            left[n] += static_cast<double>(source_left[n]);
            right[n] += static_cast<double>(source_right[n]);
        }
    } else {
        // A straight line from full level down to silence: the gain steps
        // down by 1 / fade_length a frame, and the last frame is silent.
        count = std::min(count, voice.fade_left);
        const auto length = static_cast<double>(voice.fade_length);
        for (std::size_t n = 0; n < count; ++n) {
            --voice.fade_left;
            const double gain = static_cast<double>(voice.fade_left) / length;
            left[n] += gain * static_cast<double>(source_left[n]);
            right[n] += gain * static_cast<double>(source_right[n]);
        }
    }
    voice.position += count;

    // Without a loop, a clip stops at its end (AUD-40).
    if (voice.position >= audio.frames() || (voice.fade_length != 0 && voice.fade_left == 0)) {
        voice = Voice{};
    }
}

} // namespace

void TrackPlayer::launch(const ClipNode& clip, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    stop(fade_frames);
    playing_ = Voice{.audio = clip.audio.get(), .clip = clip.id};
}

void TrackPlayer::stop(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    if (playing_.audio == nullptr) {
        return;
    }
    // Into a free fading voice; if there is none (several launches within
    // one fade), in place of the one closest to silence.
    Voice* slot = &fading_[0];
    for (Voice& voice : fading_) {
        if (voice.audio == nullptr) {
            slot = &voice;
            break;
        }
        if (voice.fade_left < slot->fade_left) {
            slot = &voice;
        }
    }
    *slot = playing_;
    slot->fade_length = fade_frames;
    slot->fade_left = fade_frames;
    playing_ = Voice{};
}

void TrackPlayer::keep_only(std::span<const ClipNode> clips, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    if (playing_.audio == nullptr) {
        return;
    }
    const bool kept = std::any_of(clips.begin(), clips.end(), [this](const ClipNode& clip) {
        return clip.id == playing_.clip && clip.audio.get() == playing_.audio;
    });
    if (!kept) {
        stop(fade_frames);
    }
    // Voices already fading out keep fading: the audio thread holds the graph
    // their audio came from until every fade started before the swap is over.
}

void TrackPlayer::render(double* left, double* right, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    render_voice(playing_, left, right, frames);
    for (Voice& voice : fading_) {
        render_voice(voice, left, right, frames);
    }
}

RenderGraph::RenderGraph(const Project& project)
    : tracks_(project.tracks().size()), time_signature_(project.time_signature())
{
    for (std::size_t t = 0; t < tracks_.size(); ++t) {
        const AudioTrack& track = project.tracks()[t];
        TrackNode& node = tracks_[t];
        node.id = track.id;
        for (const Slot& slot : track.slots) {
            if (slot.clip) {
                node.clips.push_back(ClipNode{.id = slot.clip->id, .audio = slot.clip->audio});
            }
        }
    }
}

TrackNode* RenderGraph::find(TrackId id) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        if (track.id == id) {
            return &track;
        }
    }
    return nullptr;
}

const TrackNode* RenderGraph::find(TrackId id) const noexcept EVENFLOW_REALTIME
{
    for (const TrackNode& track : tracks_) {
        if (track.id == id) {
            return &track;
        }
    }
    return nullptr;
}

void RenderGraph::take_over_from(RenderGraph& previous, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        if (TrackNode* old = previous.find(track.id)) {
            track.player = old->player;
            old->player = TrackPlayer{};
            track.player.keep_only(track.clips, fade_frames);
            track.published_clip.store(old->published_clip.load(std::memory_order_relaxed),
                                       std::memory_order_relaxed);
            track.published_position.store(
                old->published_position.load(std::memory_order_relaxed),
                std::memory_order_relaxed);
        }
    }
    // Tracks the edit removed fade out in the old graph.
    for (TrackNode& old : previous.tracks()) {
        old.player.stop(fade_frames);
    }
}

} // namespace evenflow::engine
