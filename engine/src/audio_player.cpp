// SPDX-License-Identifier: AGPL-3.0-or-later

#include "audio_player.hpp"

#include "high_quality_voice.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {
namespace {

// A stretched voice (Repitch, AUD-30): it moves through the clip by
// `ticks_per_frame` a frame, and each frame plays the audio the Anchors put at
// that tick, read at a fractional position. It loops by going back from the
// loop's end to its start, keeping the fraction of a tick, so the loop never
// drifts however long it runs. Where it runs at exactly its own speed it
// plays the file's whole frames instead (AUD-32), crossfading between the two
// over `fade_frames` (Voice::direct).
void render_stretched(Voice& voice, double* left, double* right, std::size_t frames,
                      std::size_t fade_frames, double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    const StretchPlan& plan = *voice.plan;
    const AudioData& audio = *voice.audio;
    const float* source_left = audio.channel(0).data();
    const float* source_right = audio.channel(audio.channel_count() - 1).data();
    const auto size = static_cast<std::ptrdiff_t>(audio.frames());
    const std::size_t count = voice.fade_length != 0 ? std::min(frames, voice.fade_left) : frames;
    const auto length = static_cast<double>(voice.fade_length);

    // The position is `tick` plus `elapsed` frames at `rate`, one product
    // rather than a sum of many, so it stays exact however long the clip
    // plays; a change of tempo, or a loop, starts a new base.
    if (voice.rate == 0.0) {
        // The first render: at its own speed, it plays the file from the start.
        voice.start_direct(
            at_own_speed(ticks_per_frame, plan.map.frames_per_tick_at(voice.tick, voice.anchor_hint)),
            plan.map.frame_at(voice.tick, voice.anchor_hint), fade_frames);
    }
    if (voice.rate != ticks_per_frame) {
        voice.tick += static_cast<double>(voice.elapsed) * voice.rate;
        voice.elapsed = 0;
        voice.rate = ticks_per_frame;
    }
    double frame = 0.0;
    bool finished = false;
    for (std::size_t n = 0; n < count; ++n, ++voice.elapsed) {
        double tick = voice.tick + static_cast<double>(voice.elapsed) * voice.rate;
        if (plan.loop) {
            if (tick >= plan.loop_end_tick) {
                tick = plan.loop_start_tick
                       + std::fmod(tick - plan.loop_start_tick,
                                   plan.loop_end_tick - plan.loop_start_tick);
                voice.tick = tick;
                voice.elapsed = 0;
            }
        } else if (tick >= plan.end_tick) {
            finished = true;
            break;
        }
        frame = plan.map.frame_at(tick, voice.anchor_hint);
        // A position a hair from a whole frame is that frame.
        const double nearest = std::round(frame);
        if (std::abs(frame - nearest) < 1.0e-9) {
            frame = nearest;
        }
        double read = frame;
        const double direct = voice.follow_speed(
            at_own_speed(voice.rate, plan.map.frames_per_tick_at(tick, voice.anchor_hint)), frame,
            fade_frames, read);
        if (voice.gain_left != 0) {
            voice.gain += voice.gain_step;
            if (--voice.gain_left == 0) {
                voice.gain = voice.gain_target;
            }
        }
        double gain = voice.gain;
        if (voice.fade_length != 0) {
            --voice.fade_left;
            gain *= static_cast<double>(voice.fade_left) / length;
        }
        if (direct == 0.0 || direct == 1.0) {
            const double at = direct == 0.0 ? frame : read;
            left[n] += gain * interpolate(source_left, size, at);
            right[n] += gain * interpolate(source_right, size, at);
        } else {
            const double stretched = 1.0 - direct;
            left[n] += gain
                       * (stretched * interpolate(source_left, size, frame)
                          + direct * interpolate(source_left, size, read));
            right[n] += gain
                        * (stretched * interpolate(source_right, size, frame)
                           + direct * interpolate(source_right, size, read));
        }
    }
    voice.position = frame > 0.0 ? static_cast<std::size_t>(frame) : 0;

    if (finished
        || (!plan.loop
            && voice.tick + static_cast<double>(voice.elapsed) * voice.rate >= plan.end_tick)
        || (voice.fade_length != 0 && voice.fade_left == 0)) {
        voice = Voice{};
    }
}

// Adds the voice's next `frames` frames to `left` and `right`, and silences
// it once its audio, its end or its fade has run out.
void render_voice(Voice& voice, double* left, double* right, std::size_t frames,
                  std::size_t fade_frames, double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    if (voice.audio == nullptr) {
        return;
    }
    if (voice.plan != nullptr) {
        if (voice.stretcher != nullptr) {
            render_high_quality(voice, left, right, frames, fade_frames, ticks_per_frame);
        } else {
            render_stretched(voice, left, right, frames, fade_frames, ticks_per_frame);
        }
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

double interpolate(const float* data, std::ptrdiff_t size, double position) noexcept
    EVENFLOW_REALTIME
{
    const double whole = std::floor(position);
    const auto index = static_cast<std::ptrdiff_t>(whole);
    if (index < 0 || index >= size) {
        return 0.0;
    }
    const auto at = [&](std::ptrdiff_t n) {
        return static_cast<double>(data[std::clamp<std::ptrdiff_t>(n, 0, size - 1)]);
    };
    const double t = position - whole;
    const double p1 = at(index);
    if (t == 0.0) {
        return p1;
    }
    const double p0 = at(index - 1);
    const double p2 = at(index + 1);
    const double p3 = at(index + 2);
    return p1 + 0.5 * t
                    * (p2 - p0
                       + t * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3
                              + t * (3.0 * (p1 - p2) + p3 - p0)));
}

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

void Voice::start_direct(bool own_speed, double frame, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    direct = own_speed ? std::max<std::size_t>(fade_frames, 1) : 0;
    direct_phase = frame - std::round(frame);
}

double Voice::follow_speed(bool own_speed, double frame, std::size_t fade_frames,
                           double& read) noexcept EVENFLOW_REALTIME
{
    if (direct == 0) {
        // Direct play would begin here, from the frame this one is nearest.
        direct_phase = frame - std::round(frame);
    }
    const std::size_t full = std::max<std::size_t>(fade_frames, 1);
    if (own_speed) {
        direct = std::min(direct + 1, full);
    } else if (direct > 0) {
        direct = std::min(direct - 1, full);
    }
    read = frame - direct_phase;
    if (direct == full) {
        read = std::round(read);
        return 1.0;
    }
    if (direct == 0) {
        return 0.0;
    }
    // Half a cosine, which starts and ends flat: the two sounds can differ
    // (the stretcher's phase drifts from the file's), and a straight line's
    // corners would put a kink of that difference into the sound.
    return 0.5
           - 0.5 * std::cos(std::numbers::pi * static_cast<double>(direct)
                            / static_cast<double>(full));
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

void AudioPlayer::launch(const ClipNode& clip, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    pending_ = PendingAction{};
    start(clip.id, clip.audio.get(), clip.settings, fade_frames);
}

void AudioPlayer::stop(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    pending_ = PendingAction{};
    fade_out_playing(fade_frames);
}

void AudioPlayer::launch_at(const ClipNode& clip, Tick boundary) noexcept EVENFLOW_REALTIME
{
    pending_ = PendingAction{.kind = PendingAction::Kind::launch,
                             .tick = boundary,
                             .clip = clip.id,
                             .audio = clip.audio.get(),
                             .settings = clip.settings};
}

void AudioPlayer::stop_at(Tick boundary) noexcept EVENFLOW_REALTIME
{
    pending_ = PendingAction{.kind = PendingAction::Kind::stop, .tick = boundary, .clip = {}, .audio = nullptr, .settings = {}};
}

void AudioPlayer::start(ClipId clip, const AudioData* audio, const ClipSettings& settings,
                        std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    fade_out_playing(fade_frames);
    if (settings.stretch != nullptr && audio != nullptr) {
        // From the clip's start marker, in ticks (AUD-40).
        playing_ = Voice{.audio = audio,
                         .clip = clip,
                         .gain = settings.gain,
                         .gain_target = settings.gain,
                         .plan = settings.stretch,
                         .tick = settings.stretch->start_tick};
        // In High quality, from silence, so it starts on this sample (AUD-34).
        if (settings.stretch->stretchers != nullptr) {
            if (Stretcher* stretcher = settings.stretch->stretchers->take()) {
                start_high_quality(playing_, *stretcher, settings.stretch->start_tick, false);
            }
        }
        return;
    }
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

void AudioPlayer::update_playing(const ClipSettings& settings, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    Voice& voice = playing_;
    // A clip that is stretched or not since it started stops, and fades out.
    if ((voice.plan != nullptr) != (settings.stretch != nullptr)) {
        fade_out_playing(fade_frames);
        return;
    }
    if (voice.plan != nullptr) {
        // Another Stretch mode (or the stretchers of another device rate):
        // the clip crossfades into itself, played the new way (AUD-30). So
        // does a clip in High quality with other Anchors or another loop: its
        // stretcher already holds audio from where the old ones put it.
        const StretcherPool* has = voice.stretcher != nullptr ? voice.stretcher->pool : nullptr;
        if (has != settings.stretch->stretchers.get()
            || (voice.stretcher != nullptr && !voice.plan->plays_as(*settings.stretch))) {
            crossfade_playing(settings, fade_frames);
            return;
        }
        // Moves on through the clip with its new Anchors, region and loop; the
        // plan belongs to the graph now in play.
        voice.plan = settings.stretch;
        voice.set_gain_target(settings.gain, fade_frames);
        return;
    }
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

void AudioPlayer::fade_out_playing(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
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
    StretcherPool::give_back(slot->stretcher);
    *slot = playing_;
    slot->fade_length = fade_frames;
    slot->fade_left = fade_frames;
    playing_ = Voice{};
}

void AudioPlayer::crossfade_playing(const ClipSettings& settings, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    const Voice old = playing_;
    const double tick = stretched_tick(old);
    fade_out_playing(fade_frames);
    playing_ = Voice{.audio = old.audio,
                     .clip = old.clip,
                     .gain = 0.0,
                     .gain_target = 0.0,
                     .plan = settings.stretch,
                     .tick = tick};
    playing_.set_gain_target(settings.gain, fade_frames);
    if (settings.stretch->stretchers != nullptr) {
        if (Stretcher* stretcher = settings.stretch->stretchers->take()) {
            // Led in by the audio before `tick`, as it was playing.
            start_high_quality(playing_, *stretcher, tick, true);
        }
    }
}

void AudioPlayer::keep_only(std::span<const ClipNode> clips, std::size_t fade_frames) noexcept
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

void AudioPlayer::begin_block(const TransportBlock& block) noexcept EVENFLOW_REALTIME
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

void AudioPlayer::render(double* left, double* right, std::size_t frames,
                         std::size_t fade_frames, double ticks_per_frame) noexcept
    EVENFLOW_REALTIME
{
    if (due_in_ == not_due || due_in_ >= frames) {
        if (due_in_ != not_due) {
            due_in_ -= frames;
        }
        render_voices(left, right, frames, fade_frames, ticks_per_frame);
        return;
    }
    // Up to the boundary as before, then from its sample on as the action
    // leaves the track (GRID-2).
    const std::size_t before = due_in_;
    render_voices(left, right, before, fade_frames, ticks_per_frame);
    const PendingAction action = pending_;
    pending_ = PendingAction{};
    due_in_ = not_due;
    if (action.kind == PendingAction::Kind::launch) {
        start(action.clip, action.audio, action.settings, fade_frames);
    } else {
        fade_out_playing(fade_frames);
    }
    render_voices(left + before, right + before, frames - before, fade_frames, ticks_per_frame);
}

void AudioPlayer::render_voices(double* left, double* right, std::size_t frames,
                                std::size_t fade_frames, double ticks_per_frame) noexcept
    EVENFLOW_REALTIME
{
    render_voice(playing_, left, right, frames, fade_frames, ticks_per_frame);
    for (Voice& voice : fading_) {
        render_voice(voice, left, right, frames, fade_frames, ticks_per_frame);
    }
}

} // namespace evenflow::engine
