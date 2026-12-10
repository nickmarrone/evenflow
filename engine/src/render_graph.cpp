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
    pending_ = PendingAction{};
    start(clip.id, clip.audio.get(), fade_frames);
}

void TrackPlayer::stop(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    pending_ = PendingAction{};
    fade_out_playing(fade_frames);
}

void TrackPlayer::launch_at(const ClipNode& clip, Tick boundary) noexcept EVENFLOW_REALTIME
{
    pending_ = PendingAction{.kind = PendingAction::Kind::launch,
                             .tick = boundary,
                             .clip = clip.id,
                             .audio = clip.audio.get()};
}

void TrackPlayer::stop_at(Tick boundary) noexcept EVENFLOW_REALTIME
{
    pending_ = PendingAction{.kind = PendingAction::Kind::stop, .tick = boundary};
}

void TrackPlayer::start(ClipId clip, const AudioData* audio, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    fade_out_playing(fade_frames);
    playing_ = Voice{.audio = audio, .clip = clip};
}

void TrackPlayer::fade_out_playing(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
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
    const auto kept = [clips](ClipId id, const AudioData* audio) {
        return std::any_of(clips.begin(), clips.end(), [id, audio](const ClipNode& clip) {
            return clip.id == id && clip.audio.get() == audio;
        });
    };
    if (pending_.kind == PendingAction::Kind::launch && !kept(pending_.clip, pending_.audio)) {
        pending_ = PendingAction{};
        due_in_ = not_due;
    }
    if (playing_.audio != nullptr && !kept(playing_.clip, playing_.audio)) {
        fade_out_playing(fade_frames);
    }
    // Voices already fading out keep fading: the audio thread holds the graph
    // their audio came from until every fade started before the swap is over.
}

void TrackPlayer::begin_block(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    due_in_ = not_due;
    if (pending_.kind == PendingAction::Kind::none || !block.playing()) {
        return;
    }
    if (pending_.tick < block.first_tick()) {
        due_in_ = 0; // overdue, which consecutive blocks never allow: at once
    } else if (block.contains(pending_.tick)) {
        due_in_ = block.sample_offset(pending_.tick);
    }
}

void TrackPlayer::render(double* left, double* right, std::size_t frames,
                         std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    if (due_in_ == not_due || due_in_ >= frames) {
        if (due_in_ != not_due) {
            due_in_ -= frames;
        }
        render_voices(left, right, frames);
        return;
    }
    // Up to the boundary as before, then from its sample on as the action
    // leaves the track (GRID-2).
    const std::size_t before = due_in_;
    render_voices(left, right, before);
    const PendingAction action = pending_;
    pending_ = PendingAction{};
    due_in_ = not_due;
    if (action.kind == PendingAction::Kind::launch) {
        start(action.clip, action.audio, fade_frames);
    } else {
        fade_out_playing(fade_frames);
    }
    render_voices(left + before, right + before, frames - before);
}

void TrackPlayer::render_voices(double* left, double* right, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    render_voice(playing_, left, right, frames);
    for (Voice& voice : fading_) {
        render_voice(voice, left, right, frames);
    }
}

RenderGraph::RenderGraph(const Project& project)
    : tracks_(static_cast<std::size_t>(std::count_if(
          project.tracks().begin(), project.tracks().end(),
          [](const Track& track) { return track.kind == TrackKind::audio; }))),
      time_signature_(project.time_signature()),
      stop_step_(project.launch_quantization().step(project.time_signature().ticks_per_bar()))
{
    // Bar quantization follows the Project's time signature (TR-5, TR-10).
    const Tick ticks_per_bar = project.time_signature().ticks_per_bar();
    // MIDI Tracks play nothing yet, so the graph holds only Audio Tracks.
    std::size_t next = 0;
    for (const Track& track : project.tracks()) {
        if (track.kind != TrackKind::audio) {
            continue;
        }
        TrackNode& node = tracks_[next++];
        node.id = track.id;
        for (const Slot& slot : track.slots) {
            if (slot.clip) {
                const LaunchQuantization quantization =
                    slot.clip->launch_quantization.value_or(project.launch_quantization());
                node.clips.push_back(ClipNode{.id = slot.clip->id,
                                              .audio = slot.clip->audio,
                                              .launch_step = quantization.step(ticks_per_bar)});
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
            track.published_pending.store(
                track.player.pending().kind == PendingAction::Kind::launch
                    ? static_cast<std::uint64_t>(track.player.pending().clip)
                    : 0,
                std::memory_order_relaxed);
        }
    }
    // Tracks the edit removed fade out in the old graph.
    for (TrackNode& old : previous.tracks()) {
        old.player.stop(fade_frames);
    }
}

} // namespace evenflow::engine
