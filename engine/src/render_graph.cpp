// SPDX-License-Identifier: AGPL-3.0-or-later

#include "render_graph.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {
namespace {

// `frames` of a file at rate `from`, as frames at rate `to`, no more than
// `limit`.
std::size_t frames_at_rate(std::size_t frames, std::uint32_t from, std::uint32_t to,
                           std::size_t limit) noexcept
{
    if (from == to) {
        return std::min(frames, limit);
    }
    const auto scaled = std::llround(static_cast<double>(frames) * static_cast<double>(to)
                                     / static_cast<double>(from));
    return std::min(static_cast<std::size_t>(scaled), limit);
}

// Adds the voice's next `frames` frames to `left` and `right`, and silences
// it once its audio, its end or its fade has run out.
void render_voice(Voice& voice, double* left, double* right, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    if (voice.audio == nullptr) {
        return;
    }
    const AudioData& audio = *voice.audio;
    const float* source_left = audio.channel(0).data();
    // A mono source plays equally on both sides (TRK-4).
    const float* source_right = audio.channel(audio.channel_count() - 1).data();
    const std::size_t end = std::min(voice.end, audio.frames());
    std::size_t count = voice.position < end ? std::min(frames, end - voice.position) : 0;
    if (voice.fade_length != 0) {
        count = std::min(count, voice.fade_left);
    }
    const auto length = static_cast<double>(voice.fade_length);

    for (std::size_t n = 0; n < count; ++n) {
        const std::size_t frame = voice.position + n;
        if (voice.gain_left != 0) {
            voice.gain += voice.gain_step;
            if (--voice.gain_left == 0) {
                voice.gain = voice.gain_target;
            }
        }
        double gain = voice.gain * voice.edge_gain(frame);
        if (voice.fade_length != 0) {
            // A straight line from full level down to silence: the gain steps
            // down by 1 / fade_length a frame, and the last frame is silent.
            --voice.fade_left;
            gain *= static_cast<double>(voice.fade_left) / length;
        }
        left[n] += gain * static_cast<double>(source_left[frame]);
        right[n] += gain * static_cast<double>(source_right[frame]);
    }
    voice.position += count;

    // Without a loop, a clip stops at its end (AUD-40).
    if (voice.position >= end || (voice.fade_length != 0 && voice.fade_left == 0)) {
        voice = Voice{};
    }
}

} // namespace

double Voice::edge_gain(std::size_t frame) const noexcept EVENFLOW_REALTIME
{
    double edges = 1.0;
    if (fade_in != 0 && frame - start < fade_in) {
        edges = static_cast<double>(frame - start) / static_cast<double>(fade_in);
    }
    if (fade_out != 0 && end - frame <= fade_out) {
        // The last frame is silent.
        edges *= static_cast<double>(end - 1 - frame) / static_cast<double>(fade_out);
    }
    return edges;
}

void Voice::set_gain_target(double target, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (target == gain_target && gain_left == 0) {
        return;
    }
    gain_target = target;
    if (frames == 0) {
        gain = target;
        gain_left = 0;
    } else {
        gain_step = (target - gain) / static_cast<double>(frames);
        gain_left = frames;
    }
}

void TrackPlayer::launch(const ClipNode& clip, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    pending_ = PendingAction{};
    start(clip.id, clip.audio.get(), clip.settings, fade_frames);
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
                             .audio = clip.audio.get(),
                             .settings = clip.settings};
}

void TrackPlayer::stop_at(Tick boundary) noexcept EVENFLOW_REALTIME
{
    pending_ = PendingAction{.kind = PendingAction::Kind::stop, .tick = boundary, .clip = {}, .audio = nullptr, .settings = {}};
}

void TrackPlayer::start(ClipId clip, const AudioData* audio, const ClipSettings& settings,
                        std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    fade_out_playing(fade_frames);
    const std::size_t frames = audio != nullptr ? audio->frames() : 0;
    const std::size_t end = std::min(settings.end, frames);
    const std::size_t first = std::min(settings.start, end);
    // The fades go where playback starts or ends inside the file: the file's
    // own edges play as stored (AUD-32).
    playing_ = Voice{.audio = audio,
                     .clip = clip,
                     .position = first,
                     .start = first,
                     .end = end,
                     .fade_in = settings.declick && first > 0 ? fade_frames : 0,
                     .fade_out = settings.declick && end < frames ? fade_frames : 0,
                     .gain = settings.gain,
                     .gain_target = settings.gain};
}

void TrackPlayer::update_playing(const ClipSettings& settings, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    Voice& voice = playing_;
    const std::size_t frames = voice.audio->frames();
    const std::size_t new_end = std::min(settings.end, frames);
    const std::size_t new_fade_out = settings.declick && new_end < frames ? fade_frames : 0;
    if (new_end != voice.end || new_fade_out != voice.fade_out) {
        if (new_end <= voice.position + 1) {
            // The end is now behind the clip (or on its next frame): fade
            // out where it is and play on past the old end while doing so.
            voice.end = frames;
            voice.fade_out = 0;
            fade_out_playing(fade_frames);
            return;
        }
        // Fold the change in the end fade's gain into the clip's gain, which
        // then ramps back, so the sound does not step.
        Voice moved = voice;
        moved.end = new_end;
        moved.fade_out = new_fade_out;
        const double before = voice.edge_gain(voice.position);
        const double after = moved.edge_gain(voice.position);
        if (after > 0.0) {
            voice.gain *= before / after;
        }
        voice.end = new_end;
        voice.fade_out = new_fade_out;
        // Whatever ramp was running starts again from the gain now.
        voice.gain_target = voice.gain;
        voice.gain_left = 0;
    }
    voice.set_gain_target(settings.gain, fade_frames);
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
    // The clip, if the edit left it playable: still there with the same audio
    // and active.
    const auto find = [clips](ClipId id, const AudioData* audio) -> const ClipNode* {
        for (const ClipNode& clip : clips) {
            if (clip.id == id && clip.audio.get() == audio) {
                return clip.active ? &clip : nullptr;
            }
        }
        return nullptr;
    };
    if (pending_.kind == PendingAction::Kind::launch) {
        if (const ClipNode* clip = find(pending_.clip, pending_.audio)) {
            pending_.settings = clip->settings;
        } else {
            pending_ = PendingAction{};
            due_in_ = not_due;
        }
    }
    if (playing_.audio != nullptr) {
        if (const ClipNode* clip = find(playing_.clip, playing_.audio)) {
            update_playing(clip->settings, fade_frames);
        } else {
            fade_out_playing(fade_frames);
        }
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
        start(action.clip, action.audio, action.settings, fade_frames);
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

void RenderGraph::set_mixer(const Project& project) noexcept
{
    for (TrackNode& node : tracks_) {
        for (const Track& track : project.tracks()) {
            if (track.id == node.id) {
                node.mixer.gain.store(db_to_gain(track.mixer.volume_db),
                                      std::memory_order_relaxed);
                node.mixer.pan.store(track.mixer.pan, std::memory_order_relaxed);
                node.mixer.mute.store(track.mixer.mute, std::memory_order_relaxed);
                node.mixer.solo.store(track.mixer.solo, std::memory_order_relaxed);
                break;
            }
        }
    }
    main_gain_.store(db_to_gain(project.main_volume_db()), std::memory_order_relaxed);
}

bool RenderGraph::any_solo() const noexcept EVENFLOW_REALTIME
{
    return std::any_of(tracks_.begin(), tracks_.end(), [](const TrackNode& track) {
        return track.mixer.solo.load(std::memory_order_relaxed);
    });
}

void RenderGraph::mix_tracks(const MixBus& bus, std::size_t frames, bool any_solo,
                             std::size_t fade_frames, std::size_t ramp_frames) noexcept
    EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        // What the strip asks for, this block.
        const bool silent = silenced(track.mixer.mute.load(std::memory_order_relaxed),
                                     track.mixer.solo.load(std::memory_order_relaxed), any_solo);
        const double gain = silent ? 0.0 : track.mixer.gain.load(std::memory_order_relaxed);
        const PanGains pan = pan_gains(track.mixer.pan.load(std::memory_order_relaxed));
        track.left_gain.set_target(gain * pan.left, ramp_frames);
        track.right_gain.set_target(gain * pan.right, ramp_frames);

        track.meter.configure(bus.meter_slot_frames);
        // A track with nothing to play adds nothing (SIG-3); its gains still
        // move on with the clock, and its meter falls silent.
        if (track.player.idle()) {
            track.left_gain.advance(frames);
            track.right_gain.advance(frames);
            track.meter.add_silence(frames);
            track.level.publish(track.meter.take());
            continue;
        }
        std::fill_n(bus.track_left, frames, 0.0);
        std::fill_n(bus.track_right, frames, 0.0);
        track.player.render(bus.track_left, bus.track_right, frames, fade_frames);

        // Track by track, sample by sample, in 64-bit accumulators (SIG-4).
        std::size_t n = 0;
        while (n < frames) {
            if (track.left_gain.settled() && track.right_gain.settled()) {
                const double left_gain = track.left_gain.value();
                const double right_gain = track.right_gain.value();
                if (left_gain == 0.0 && right_gain == 0.0) {
                    // Silenced: the track plays on, unheard.
                    track.meter.add_silence(frames - n);
                    break;
                }
                for (; n < frames; ++n) {
                    bus.left[n] += left_gain * bus.track_left[n];
                    bus.right[n] += right_gain * bus.track_right[n];
                    track.meter.add(left_gain * bus.track_left[n], right_gain * bus.track_right[n]);
                }
                break;
            }
            const double left_gain = track.left_gain.next();
            const double right_gain = track.right_gain.next();
            bus.left[n] += left_gain * bus.track_left[n];
            bus.right[n] += right_gain * bus.track_right[n];
            track.meter.add(left_gain * bus.track_left[n], right_gain * bus.track_right[n]);
            ++n;
        }
        track.level.publish(track.meter.take());
    }
}

void RenderGraph::apply_main_volume(double* left, double* right, std::size_t frames,
                                    std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    main_ramp_.set_target(main_gain_.load(std::memory_order_relaxed), ramp_frames);
    for (std::size_t n = 0; n < frames; ++n) {
        const double gain = main_ramp_.next();
        left[n] *= gain;
        right[n] *= gain;
    }
}

RenderGraph::RenderGraph(const Project& project, const AudioSelector& select)
    : tracks_(static_cast<std::size_t>(std::count_if(
          project.tracks().begin(), project.tracks().end(),
          [](const Track& track) { return track.kind == TrackKind::audio; }))),
      time_signature_(project.time_signature()),
      stop_step_(project.launch_quantization().step(project.time_signature().ticks_per_bar()))
{
    for (const Scene& scene : project.scenes()) {
        scenes_.push_back(SceneNode{.id = scene.id, .entries = {}});
    }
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
        for (std::size_t scene = 0; scene < track.slots.size(); ++scene) {
            const Slot& slot = track.slots[scene];
            if (scene < scenes_.size()) {
                scenes_[scene].entries.push_back(SceneEntry{
                    .track = next - 1,
                    .clip = !slot.clip         ? SceneEntry::stop
                            : slot.clip->active ? node.clips.size()
                                                : SceneEntry::skip});
            }
            if (slot.clip) {
                const LaunchQuantization quantization =
                    slot.clip->launch_quantization.value_or(project.launch_quantization());
                const AudioClip& clip = *slot.clip;
                // The clip's region is in frames of its file; the audio the
                // graph plays may be at another rate.
                const auto audio = select(clip.audio);
                const AudioData& played = *audio;
                const auto frames_here = [&](std::size_t frames) {
                    return frames_at_rate(frames, clip.audio->sample_rate(), played.sample_rate(),
                                          played.frames());
                };
                node.clips.push_back(ClipNode{
                    .id = clip.id,
                    .audio = audio,
                    .settings = {.start = frames_here(clip.start),
                                 .end = frames_here(clip.region_end()),
                                 .gain = db_to_gain(clip.gain_db),
                                 .declick = clip.declick},
                    .active = clip.active,
                    .launch_step = quantization.step(ticks_per_bar)});
            }
        }
    }
    set_mixer(project);
}

void RenderGraph::launch_scene(SceneId scene, Tick first_tick, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    for (const SceneNode& node : scenes_) {
        if (node.id != scene) {
            continue;
        }
        // One boundary for the whole Scene, so its clips start together.
        const bool at_once = stop_step_ == 0;
        const Tick boundary = at_once ? 0 : next_launch_boundary(first_tick, stop_step_);
        for (const SceneEntry& entry : node.entries) {
            TrackNode& track = tracks_[entry.track];
            if (entry.clip == SceneEntry::skip) {
                continue;
            }
            if (entry.clip == SceneEntry::stop) {
                if (at_once) {
                    track.player.stop(fade_frames);
                } else {
                    track.player.stop_at(boundary);
                }
            } else if (at_once) {
                track.player.launch(track.clips[entry.clip], fade_frames);
            } else {
                track.player.launch_at(track.clips[entry.clip], boundary);
            }
        }
        return;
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
            track.left_gain = old->left_gain;
            track.right_gain = old->right_gain;
            track.meter = old->meter;
            track.level.take_over_from(old->level);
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
    main_ramp_ = previous.main_ramp_;
    // Tracks the edit removed fade out in the old graph.
    for (TrackNode& old : previous.tracks()) {
        old.player.stop(fade_frames);
    }
}

} // namespace evenflow::engine
