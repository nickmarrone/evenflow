// SPDX-License-Identifier: AGPL-3.0-or-later

#include "render_graph.hpp"

#include "high_quality_voice.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>
#include <string>
#include <variant>

namespace evenflow::engine {
namespace {

// How long a CV output that a pitch and gate device sends to goes on showing
// that it clipped, after the last sample that did, in seconds.
constexpr double clip_seconds = 0.25;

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

void MidiPlayer::end_note(std::uint8_t pitch, std::uint32_t frame, const NoteOutputs& out) noexcept
    EVENFLOW_REALTIME
{
    ends_at_[pitch] = not_sounding;
    --sounding_;
    send_note_off(sent_to_, pitch, frame, out);
}

void MidiPlayer::end_all(std::uint32_t frame, const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    for (std::uint8_t pitch = 0; sounding_ > 0 && pitch <= MidiNote::max_pitch; ++pitch) {
        if (ends_at_[pitch] != not_sounding) {
            end_note(pitch, frame, out);
        }
    }
}

void MidiPlayer::send_note_on(const MidiDestination& to, std::uint8_t pitch,
                              std::uint8_t velocity, std::uint32_t frame,
                              const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    if (to.instrument != nullptr) {
        if (out.instrument != nullptr && out.instrument->play(to.instrument)) {
            out.instrument->note_on(pitch, velocity, frame);
        }
    } else if (to.pitch_gate) {
        if (out.pitch_gate != nullptr) {
            out.pitch_gate->note_on(pitch, velocity, frame);
        }
    } else if (to.port >= 0 && static_cast<std::size_t>(to.port) < out.ports.size()) {
        out.ports[static_cast<std::size_t>(to.port)]->push(
            frame, MidiMessage::note_on(to.channel, pitch, velocity));
    }
}

void MidiPlayer::send_note_off(const MidiDestination& to, std::uint8_t pitch, std::uint32_t frame,
                               const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    if (to.instrument != nullptr) {
        if (out.instrument != nullptr && out.instrument->play(to.instrument)) {
            out.instrument->note_off(pitch, frame);
        }
    } else if (to.pitch_gate) {
        if (out.pitch_gate != nullptr) {
            out.pitch_gate->note_off(pitch, frame);
        }
    } else if (to.port >= 0 && static_cast<std::size_t>(to.port) < out.ports.size()) {
        out.ports[static_cast<std::size_t>(to.port)]->push(frame,
                                                           MidiMessage::note_off(to.channel, pitch));
    }
}

void MidiPlayer::preview(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frames) noexcept
    EVENFLOW_REALTIME
{
    if (pitch > MidiNote::max_pitch || velocity == 0) {
        return;
    }
    preview_velocity_[pitch] = std::min(velocity, MidiNote::max_velocity);
    preview_length_[pitch] = std::max<std::uint32_t>(frames, 1);
    previews_ = true;
}

void MidiPlayer::end_all_previews(std::uint32_t frame, const NoteOutputs& out) noexcept
    EVENFLOW_REALTIME
{
    for (std::uint8_t pitch = 0; pitch <= MidiNote::max_pitch; ++pitch) {
        if (previewing_[pitch]) {
            send_note_off(preview_sent_to_, pitch, frame, out);
            previewing_[pitch] = false;
        }
        preview_left_[pitch] = 0;
    }
}

void MidiPlayer::render_preview(std::uint32_t frames, MidiDestination destination,
                                const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    if (!previews_) {
        return;
    }
    // Notes that sound where the track no longer sends end there, now.
    if (end_previews_ || !(preview_sent_to_ == destination)) {
        end_all_previews(0, out);
        if (end_previews_) {
            preview_velocity_.fill(0);
            end_previews_ = false;
        }
    }
    preview_sent_to_ = destination;
    bool any = false;
    for (std::uint8_t pitch = 0; pitch <= MidiNote::max_pitch; ++pitch) {
        if (preview_velocity_[pitch] != 0) {
            if (previewing_[pitch]) {
                send_note_off(destination, pitch, 0, out);
            }
            send_note_on(destination, pitch, preview_velocity_[pitch], 0, out);
            preview_velocity_[pitch] = 0;
            previewing_[pitch] = true;
            preview_left_[pitch] = preview_length_[pitch];
        }
        if (previewing_[pitch]) {
            if (preview_left_[pitch] < frames) {
                send_note_off(destination, pitch, preview_left_[pitch], out);
                previewing_[pitch] = false;
                preview_left_[pitch] = 0;
            } else {
                preview_left_[pitch] -= frames;
                any = true;
            }
        }
    }
    previews_ = any;
}

void MidiPlayer::silence(const NoteOutputs& out) noexcept EVENFLOW_REALTIME
{
    end_all_previews(0, out);
    preview_velocity_.fill(0);
    previews_ = false;
    end_all(0, out);
    playing_ = false;
    pending_ = Pending::none;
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
                        MidiDestination destination, const NoteOutputs& out) noexcept
    EVENFLOW_REALTIME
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
        sent_to_ = destination;
        return;
    }
    // Notes sounding where the track no longer sends end there, now.
    if (sounding_ > 0 && !(sent_to_ == destination)) {
        end_all(0, out);
    }
    sent_to_ = destination;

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
            send_note_on(sent_to_, note.pitch, note.velocity, frame, out);
        }
    }
    position_ = playing_ ? anchor_clip_ + (block_end - anchor_transport_) : 0;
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

void TrackPlayer::update_playing(const ClipSettings& settings, std::size_t fade_frames) noexcept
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
    StretcherPool::give_back(slot->stretcher);
    *slot = playing_;
    slot->fade_length = fade_frames;
    slot->fade_left = fade_frames;
    playing_ = Voice{};
}

void TrackPlayer::crossfade_playing(const ClipSettings& settings, std::size_t fade_frames) noexcept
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

void TrackPlayer::render_voices(double* left, double* right, std::size_t frames,
                                std::size_t fade_frames, double ticks_per_frame) noexcept
    EVENFLOW_REALTIME
{
    render_voice(playing_, left, right, frames, fade_frames, ticks_per_frame);
    for (Voice& voice : fading_) {
        render_voice(voice, left, right, frames, fade_frames, ticks_per_frame);
    }
}

void RenderGraph::set_mixer(const Project& project) noexcept
{
    for (TrackNode& node : tracks_) {
        for (const Track& track : project.tracks()) {
            if (track.id == node.id) {
                node.mixer.gain.store(db_to_gain(track.mixer.volume_db),
                                      std::memory_order_relaxed);
                node.mixer.travel.store(volume_travel(track.mixer.volume_db),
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

void RenderGraph::reserve_block(std::size_t frames)
{
    for (TrackNode& track : tracks_) {
        if (track.out_left.size() < frames) {
            track.out_left.assign(frames, 0.0);
            track.out_right.assign(frames, 0.0);
            track.ramp_left.assign(frames, 0.0);
            track.ramp_right.assign(frames, 0.0);
        }
    }
    for (LfoNode& lfo : lfos_) {
        if (lfo.values.size() < frames) {
            lfo.values.assign(frames, 0.0);
        }
    }
    for (CvLine& line : cv_lines_) {
        if (line.dynamic && line.scratch.size() < frames) {
            line.scratch.assign(frames, 0.0);
        }
    }
}

namespace {

// Runs `body(track)` for every track of `tracks`, in parallel on `pool` when
// there is one.
template <typename Body>
void for_each_track(WorkerPool* pool, std::vector<TrackNode>& tracks, Body& body) noexcept
    EVENFLOW_REALTIME
{
    auto task = [&tracks, &body](std::size_t index) noexcept EVENFLOW_REALTIME {
        body(tracks[index]);
    };
    if (pool != nullptr) {
        pool->run(tracks.size(), task);
    } else {
        for (std::size_t n = 0; n < tracks.size(); ++n) {
            task(n);
        }
    }
}

// The modulated volume's travel at frame `n` of the block: the Base Value
// plus each Offset's strength times its LFO (MOD-1). Moves the ramps on one
// frame. Not clamped: volume_gain_at() does that.
double next_travel(TrackNode& track, std::span<const LfoNode> lfos, std::size_t n) noexcept
    EVENFLOW_REALTIME
{
    double travel = track.volume_travel.next();
    for (VolumeOffset& offset : track.volume_offsets) {
        travel += offset.strength_ramp.next() * lfos[offset.lfo].values[n];
    }
    return travel;
}

// Moves a modulated volume's ramps on `frames` frames without producing them.
void advance_travel(TrackNode& track, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    track.volume_travel.advance(frames);
    for (VolumeOffset& offset : track.volume_offsets) {
        offset.strength_ramp.advance(frames);
    }
}

} // namespace

void RenderGraph::mix_tracks(const MixBus& bus, std::size_t frames, bool any_solo,
                             std::size_t fade_frames, std::size_t ramp_frames,
                             double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    // The LFOs first: every track they modulate reads them (MOD-13).
    for (LfoNode& lfo : lfos_) {
        lfo.run(frames, bus.seconds_per_frame);
    }
    const std::span<const LfoNode> lfos = lfos_;

    // Each track on a thread of its own: its clips, its strip, its meter, into
    // its own buffers (RT-3).
    auto render_track = [&](TrackNode& track) noexcept EVENFLOW_REALTIME {
        track.mixed = 0;
        track.ramped = 0;
        // What the strip asks for, this block. A modulated volume is applied
        // sample by sample below, so the gains then carry only pan and silence.
        const bool modulated = !track.volume_offsets.empty();
        const bool silent = silenced(track.mixer.mute.load(std::memory_order_relaxed),
                                     track.mixer.solo.load(std::memory_order_relaxed), any_solo);
        const double gain = silent      ? 0.0
                            : modulated ? 1.0
                                        : track.mixer.gain.load(std::memory_order_relaxed);
        if (modulated) {
            track.volume_travel.set_target(track.mixer.travel.load(std::memory_order_relaxed),
                                           ramp_frames);
            for (VolumeOffset& offset : track.volume_offsets) {
                offset.strength_ramp.set_target(offset.strength, ramp_frames);
            }
        }
        const PanGains pan = pan_gains(track.mixer.pan.load(std::memory_order_relaxed));
        if (track.leaving) {
            track.left_gain.set_target(0.0, fade_frames);
            track.right_gain.set_target(0.0, fade_frames);
        } else {
            track.left_gain.set_target(gain * pan.left, ramp_frames);
            track.right_gain.set_target(gain * pan.right, ramp_frames);
        }

        track.meter.configure(bus.meter_slot_frames);
        double* const out_left = track.out_left.data();
        double* const out_right = track.out_right.data();
        if (track.chain == PluginChain::sent) {
            // The chain's output (PLG-11), exact in 64 bits.
            const HostedPlugin& last = *track.chain_tail;
            const float* left = last.sandbox().output(last.slot(), 0);
            const float* right = last.sandbox().output(last.slot(), 1);
            std::copy_n(left, frames, out_left);
            std::copy_n(right, frames, out_right);
        } else if (track.chain == PluginChain::silent) {
            std::fill_n(out_left, frames, 0.0);
            std::fill_n(out_right, frames, 0.0);
        } else if (track.player.idle()) {
            // A track with nothing to play adds nothing (SIG-3); its gains
            // still move on with the clock, and its meter falls silent.
            track.left_gain.advance(frames);
            track.right_gain.advance(frames);
            if (modulated && frames > 0) {
                advance_travel(track, frames - 1);
                track.published_volume_db.store(
                    volume_db_at(next_travel(track, lfos, frames - 1)), std::memory_order_relaxed);
            }
            track.meter.add_silence(frames);
            track.level.publish(track.meter.take());
            return;
        } else {
            std::fill_n(out_left, frames, 0.0);
            std::fill_n(out_right, frames, 0.0);
            track.player.render(out_left, out_right, frames, fade_frames, ticks_per_frame);
        }

        if (modulated) {
            // The volume moves every sample (MOD-13): the gains are worked out
            // for each frame, pan and silence times the modulated volume.
            double travel = track.volume_travel.value();
            for (std::size_t n = 0; n < frames; ++n) {
                travel = next_travel(track, lfos, n);
                const double volume = volume_gain_at(travel);
                const double left_gain = track.left_gain.next() * volume;
                const double right_gain = track.right_gain.next() * volume;
                track.ramp_left[n] = left_gain;
                track.ramp_right[n] = right_gain;
                track.meter.add(left_gain * out_left[n], right_gain * out_right[n]);
            }
            track.ramped = frames;
            track.mixed = frames;
            track.published_volume_db.store(volume_db_at(travel), std::memory_order_relaxed);
            track.level.publish(track.meter.take());
            return;
        }

        // The strip's gains, sample by sample while they move, and the level
        // the track adds, in 64 bits (SIG-4). The sum below applies them.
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
                track.settled_left = left_gain;
                track.settled_right = right_gain;
                for (; n < frames; ++n) {
                    track.meter.add(left_gain * out_left[n], right_gain * out_right[n]);
                }
                break;
            }
            const double left_gain = track.left_gain.next();
            const double right_gain = track.right_gain.next();
            track.ramp_left[n] = left_gain;
            track.ramp_right[n] = right_gain;
            track.meter.add(left_gain * out_left[n], right_gain * out_right[n]);
            track.ramped = ++n;
        }
        track.mixed = n;
        track.level.publish(track.meter.take());
    };
    for_each_track(bus.pool, tracks_, render_track);

    // Then the sum, track by track in order, in 64-bit accumulators (SIG-4):
    // the same however many threads rendered the tracks.
    for (const TrackNode& track : tracks_) {
        const double* const left = track.out_left.data();
        const double* const right = track.out_right.data();
        std::size_t n = 0;
        for (; n < track.ramped; ++n) {
            bus.left[n] += track.ramp_left[n] * left[n];
            bus.right[n] += track.ramp_right[n] * right[n];
        }
        for (; n < track.mixed; ++n) {
            bus.left[n] += track.settled_left * left[n];
            bus.right[n] += track.settled_right * right[n];
        }
    }
}

bool RenderGraph::prepare_plugins(const MixBus& bus, std::size_t frames, std::size_t fade_frames,
                                  double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    // The clips of every track with plugins render first, in parallel (RT-3).
    // They play on whatever becomes of their sound, so the track is where it
    // should be when its chain plays again. A MIDI Track's play nothing here:
    // its Instrument gets silence.
    bool any = false;
    for (TrackNode& track : tracks_) {
        track.chain = PluginChain::none;
        track.chain_tail = nullptr;
        any = any || track.has_chain();
    }
    if (!any) {
        return false;
    }
    auto render_clips = [&](TrackNode& track) noexcept EVENFLOW_REALTIME {
        if (!track.has_chain()) {
            return;
        }
        std::fill_n(track.out_left.data(), frames, 0.0);
        std::fill_n(track.out_right.data(), frames, 0.0);
        track.player.render(track.out_left.data(), track.out_right.data(), frames, fade_frames,
                            ticks_per_frame);
    };
    for_each_track(bus.pool, tracks_, render_clips);

    // A chain with a plugin that is missing cannot play (PLG-50); the others
    // are sent in the rounds that follow.
    for (TrackNode& track : tracks_) {
        if (!track.has_chain()) {
            continue;
        }
        const bool complete = std::none_of(track.plugins.begin(), track.plugins.end(),
                                           [](const PluginNode& plugin) { return plugin.missing(); });
        track.chain = complete ? PluginChain::sent : PluginChain::silent;
    }
    return true;
}

bool RenderGraph::send_plugins(std::uint32_t round, BlockSandboxes& sandboxes, std::size_t first,
                               std::size_t frames) noexcept EVENFLOW_REALTIME
{
    bool more = false;
    const auto first_frame = static_cast<std::uint32_t>(first);
    const auto frame_count = static_cast<std::uint32_t>(frames);
    for (TrackNode& track : tracks_) {
        InstrumentNotes* const notes = track.instrument_notes.get();
        if (!track.has_chain()) {
            continue;
        }
        if (track.chain == PluginChain::silent) {
            // Decided in prepare_plugins(): the notes it would have been sent go.
            if (round == 0 && notes != nullptr) {
                notes->skip(first_frame, frame_count);
            }
            continue;
        }
        if (track.chain != PluginChain::sent || round >= track.plugin_runs) {
            continue;
        }
        // This round's run: the Sandbox of its plugins, which all share one.
        const PluginNode* head_node = nullptr;
        for (const PluginNode& node : track.plugins) {
            if (node.runs() && node.run == round) {
                head_node = &node;
                break;
            }
        }
        Sandbox* const sandbox =
            head_node != nullptr ? sandboxes.open(head_node->plugin->sandbox()) : nullptr;
        if (sandbox == nullptr) {
            // Its Sandbox is late: the track plays silence from here on in the
            // block, and what its notes would have been are dropped (PLG-12).
            track.chain = PluginChain::silent;
            if (round == 0 && notes != nullptr) {
                notes->skip(first_frame, frame_count);
            }
            continue;
        }
        // The run's first plugin takes the clips' sound, or their notes, in
        // round 0, and the output of the run before in a later round; each
        // next one the output of the one before (TRK-1). Plugins that are
        // switched off or still loading are not in it: what reaches them goes
        // on to the next, unchanged (TRK-3).
        bool head = true;
        for (const PluginNode& node : track.plugins) {
            if (!node.runs() || node.run != round) {
                continue;
            }
            const SandboxSlot slot = node.plugin->slot();
            sandbox->add_to_block(slot, !head);
            if (head) {
                float* left = sandbox->input(slot, 0);
                float* right = sandbox->input(slot, 1);
                if (round == 0) {
                    if (notes != nullptr && node.is_instrument) {
                        notes->send(*sandbox, slot, first_frame, frame_count);
                    }
                    for (std::size_t n = 0; n < frames; ++n) {
                        left[n] = static_cast<float>(track.out_left[n]);
                        right[n] = static_cast<float>(track.out_right[n]);
                    }
                } else {
                    // The run before is done (the round's wait said so), and its
                    // output is floats: copied as they are, to the bit.
                    const HostedPlugin& before = *track.chain_tail;
                    std::copy_n(before.sandbox().output(before.slot(), 0), frames, left);
                    std::copy_n(before.sandbox().output(before.slot(), 1), frames, right);
                }
                head = false;
            }
            track.chain_tail = node.plugin.get();
        }
        more = more || round + 1 < track.plugin_runs;
    }
    return more;
}

bool RenderGraph::send_parameter(std::uint32_t round, std::uint64_t serial,
                                 std::uint32_t parameter, double value) noexcept EVENFLOW_REALTIME
{
    for (const TrackNode& track : tracks_) {
        if (track.chain != PluginChain::sent) {
            continue;
        }
        for (const PluginNode& node : track.plugins) {
            // One that is off or loading takes no block, so a value for it waits;
            // so does one whose run is in another round.
            if (!node.runs() || node.run != round || node.plugin->serial() != serial) {
                continue;
            }
            PluginEvent event;
            event.kind = PluginEvent::Kind::param_value;
            event.offset = 0;
            event.id = parameter;
            event.value = value;
            return node.plugin->sandbox().add_event(node.plugin->slot(), event);
        }
    }
    return false;
}

void RenderGraph::plugins_late(std::uint32_t round, const Sandbox& sandbox) noexcept
    EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        if (track.chain != PluginChain::sent) {
            continue;
        }
        const bool ran_in_it = std::any_of(
            track.plugins.begin(), track.plugins.end(), [&](const PluginNode& node) {
                return node.runs() && node.run == round && &node.plugin->sandbox() == &sandbox;
            });
        if (ran_in_it) {
            track.chain = PluginChain::silent;
        }
    }
}

void RenderGraph::render_midi(const TransportBlock& block,
                              std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        InstrumentNotes* const notes = track.instrument_notes.get();
        if (notes != nullptr) {
            notes->begin_block();
        }
        PitchGateVoices* const voices =
            track.pitch_gate != nullptr ? &track.pitch_gate->voices : nullptr;
        if (voices != nullptr) {
            voices->begin_block();
        }
        // An Instrument on its way out fades with its notes held: ending them
        // would cut off one that has no release.
        const NoteOutputs out{.ports = ports,
                              .instrument = track.leaving ? nullptr : notes,
                              .pitch_gate = voices};
        track.midi_player.render(block, track.midi_clips, track.midi_destination, out);
        track.midi_player.render_preview(block.frames(), track.midi_destination, out);
    }
}

void RenderGraph::silence_midi(std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        PitchGateVoices* const voices =
            track.pitch_gate != nullptr ? &track.pitch_gate->voices : nullptr;
        track.midi_player.silence(NoteOutputs{
            .ports = ports, .instrument = track.instrument_notes.get(), .pitch_gate = voices});
        if (voices != nullptr) {
            voices->silence();
        }
    }
}

namespace {
// At least one frame, so that a pulse is never lost.
std::uint32_t frames_of(double milliseconds, double seconds_per_frame) noexcept EVENFLOW_REALTIME
{
    return static_cast<std::uint32_t>(
        std::max(1.0, std::round(milliseconds * 1.0e-3 / seconds_per_frame)));
}

// Adds the clock device's high level to the frames [from, to) of `volts`.
void raise(double* volts, std::size_t from, std::size_t to) noexcept EVENFLOW_REALTIME
{
    if (volts != nullptr) {
        for (std::size_t n = from; n < to; ++n) {
            volts[n] += ClockDevice::high_volts;
        }
    }
}
} // namespace

void ClockNode::take_over_from(const ClockNode& before) noexcept EVENFLOW_REALTIME
{
    high_left = before.high_left;
    reset_left = before.reset_left;
}

std::uint32_t ClockNode::width_frames(double period_frames, double seconds_per_frame) const
    noexcept EVENFLOW_REALTIME
{
    if (settings.width_mode == ClockWidthMode::milliseconds) {
        return frames_of(settings.width_ms, seconds_per_frame);
    }
    return static_cast<std::uint32_t>(
        std::max(1.0, std::round(period_frames * settings.width_percent / 100.0)));
}

void ClockNode::render(const TransportBlock& transport, std::size_t first, std::size_t count,
                       double seconds_per_frame, double* clock, double* reset,
                       double* run) noexcept EVENFLOW_REALTIME
{
    if (!transport.playing()) {
        high_left = 0; // 0 V at once (CV-33)
        reset_left = 0;
        return;
    }
    render_pulses(transport, first, count, seconds_per_frame, clock);
    render_reset(transport.starts() && first == 0, count, seconds_per_frame, reset);
    raise(run, 0, count);
}

void ClockNode::render_reset(bool starts, std::size_t count, double seconds_per_frame,
                             double* volts) noexcept EVENFLOW_REALTIME
{
    std::size_t from = 0;
    if (starts) {
        // One still high drops for a frame first, so that this one rises too.
        from = reset_left > 0 ? 1 : 0;
        reset_left = frames_of(settings.reset_width_ms, seconds_per_frame);
    }
    const std::size_t to = std::min<std::size_t>(reset_left, count);
    raise(volts, from, to);
    reset_left -= static_cast<std::uint32_t>(to);
}

void ClockNode::render_pulses(const TransportBlock& transport, std::size_t first,
                              std::size_t count, double seconds_per_frame,
                              double* volts) noexcept EVENFLOW_REALTIME
{
    const Tick per_pulse = ticks_per_quarter_note / settings.pulses_per_quarter;
    const double period_frames = static_cast<double>(per_pulse) / transport.rate().ticks_per_sample();
    // The pulse in progress runs up to frame `until`, leaving the frame before
    // the next pulse low.
    std::size_t at = first;
    const auto run_to = [&](std::size_t until, bool before_pulse) {
        const std::size_t room = until - at;
        const std::size_t high = std::min<std::size_t>(
            high_left, before_pulse && room > 0 ? room - 1 : room);
        raise(volts, at - first, at - first + high);
        high_left -= static_cast<std::uint32_t>(std::min<std::size_t>(high_left, room));
        at = until;
    };
    const std::size_t end = first + count;
    Tick pulse = (transport.first_tick() + per_pulse - 1) / per_pulse * per_pulse;
    for (; pulse < transport.end_tick(); pulse += per_pulse) {
        const std::size_t start = transport.sample_offset(pulse);
        if (start < first) {
            continue; // in an earlier chunk of this block
        }
        if (start >= end) {
            break;
        }
        run_to(start, true);
        high_left = width_frames(period_frames, seconds_per_frame);
    }
    // A pulse on the very next frame, in the next chunk or block, needs the last
    // frame here low: a faster tempo can bring it on before this one's width is up.
    const std::int64_t next = transport.rate().samples_until(transport.start(), pulse);
    run_to(end, next == static_cast<std::int64_t>(end));
}

void RenderGraph::render_cv(const TransportBlock& transport, std::span<float* const> outputs,
                            std::size_t first, std::size_t count,
                            double seconds_per_frame) noexcept EVENFLOW_REALTIME
{
    // The static part of every line a device sends to, which the devices' voltages add to.
    for (CvLine& line : cv_lines_) {
        if (line.dynamic) {
            std::fill_n(line.scratch.data(), count, line.volts);
        }
    }
    const auto scratch = [this](std::ptrdiff_t line) -> double* {
        return line == PitchGateNode::no_line
                   ? nullptr
                   : cv_lines_[static_cast<std::size_t>(line)].scratch.data();
    };
    for (TrackNode& track : tracks_) {
        for (ClockNode& clock : track.clocks) {
            clock.render(transport, first, count, seconds_per_frame, scratch(clock.line),
                         scratch(clock.reset_line), scratch(clock.run_line));
        }
        if (track.pitch_gate == nullptr) {
            continue;
        }
        PitchGateNode& node = *track.pitch_gate;
        const auto frames = static_cast<std::uint32_t>(
            std::llround(node.settings.retrigger_ms * 1.0e-3 / seconds_per_frame));
        const std::span<PitchGateVoice> voices = node.voices.voices();
        for (std::size_t v = 0; v < voices.size(); ++v) {
            const PitchGateNode::VoiceLines& lines = node.lines[v];
            voices[v].render(static_cast<std::uint32_t>(first), count, node.settings, frames,
                             scratch(lines.pitch), scratch(lines.gate), scratch(lines.velocity));
        }
    }
    // Then through each line's calibration, span and clamp (CV-3, CV-4, CV-5).
    const auto hold = static_cast<std::size_t>(clip_seconds / seconds_per_frame);
    for (CvLine& line : cv_lines_) {
        if (!line.dynamic) {
            continue;
        }
        bool clipped_any = false;
        float* const output = line.channel < outputs.size() ? outputs[line.channel] + first : nullptr;
        for (std::size_t n = 0; n < count; ++n) {
            bool clipped = false;
            const float sample = line.sample_for(line.scratch[n], clipped);
            clipped_any = clipped_any || clipped;
            if (output != nullptr) {
                output[n] = sample;
            }
        }
        line.clip_hold = clipped_any ? hold : line.clip_hold - std::min(line.clip_hold, count);
        line.dynamic_clipping.store(line.clip_hold > 0, std::memory_order_relaxed);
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

namespace {

// What clips with no media play (AUD-50): about a second of silence. Every
// graph shares the one buffer, because a playing clip goes on through an edit
// only if the new graph holds the same audio for it (keep_only()).
const std::shared_ptr<const AudioData>& offline_silence()
{
    static const auto silence = std::make_shared<const AudioData>(
        48'000, std::vector<std::vector<float>>(1, std::vector<float>(48'000)));
    return silence;
}

// One function out of several, for std::visit.
template <typename... Functions>
struct Overloaded : Functions... {
    using Functions::operator()...;
};
template <typename... Functions>
Overloaded(Functions...) -> Overloaded<Functions...>;

} // namespace

RenderGraph::RenderGraph(const Project& project, const AudioSelector& select,
                         std::span<const CvOutput> cv_outputs,
                         std::span<const std::string> midi_ports,
                         const PluginResolver& resolve, const StretcherSelector& stretchers)
    : tracks_(project.tracks().size()),
      cv_lines_(cv_outputs.size()),
      time_signature_(project.time_signature()),
      stop_step_(project.launch_quantization().step(project.time_signature().ticks_per_bar()))
{
    for (const Scene& scene : project.scenes()) {
        scenes_.push_back(SceneNode{.id = scene.id, .entries = {}});
    }
    for (std::size_t n = 0; n < cv_outputs.size(); ++n) {
        const CvOutput& output = cv_outputs[n];
        CvLine& line = cv_lines_[n];
        line.channel = output.channel;
        line.span_volts = output.span_volts;
        line.calibration = output.calibration;
        line.test_volts = output.test_volts;
    }
    // The CV line a device's output is, or no_line if it names none of the
    // audio device's CV outputs: what the device sends there is then not sent.
    const auto line_of = [&](const std::optional<std::string>& name) {
        const auto found = name ? std::ranges::find(cv_outputs, *name, &CvOutput::name)
                                : cv_outputs.end();
        return found == cv_outputs.end() ? PitchGateNode::no_line
                                         : static_cast<std::ptrdiff_t>(found - cv_outputs.begin());
    };
    // The same for a device that changes the voltage as it plays.
    const auto dynamic_line_of = [&](const std::optional<std::string>& name) {
        const std::ptrdiff_t line = line_of(name);
        if (line != PitchGateNode::no_line) {
            cv_lines_[static_cast<std::size_t>(line)].dynamic = true;
        }
        return line;
    };
    // Bar quantization follows the Project's time signature (TR-5, TR-10).
    const Tick ticks_per_bar = project.time_signature().ticks_per_bar();
    std::size_t next = 0;
    for (const Track& track : project.tracks()) {
        TrackNode& node = tracks_[next++];
        node.id = track.id;
        node.kind = track.kind;
        // The chain, in order. Every kind of Device is compiled here: one that
        // is missing does not build.
        const auto add_plugin = [&](const PluginDevice& device) {
            const bool is_instrument = device.role == PluginRole::instrument;
            // A MIDI Track without an Instrument has no audio to put through
            // an effect.
            if (!is_instrument && track.kind != TrackKind::audio && track.instrument() == nullptr) {
                return;
            }
            ResolvedPlugin resolved = resolve ? resolve(device) : ResolvedPlugin{};
            node.plugins.push_back(PluginNode{.id = device.id,
                                              .plugin = std::move(resolved.plugin),
                                              .is_instrument = is_instrument,
                                              .enabled = device.enabled,
                                              .loading = resolved.loading});
            const HostedPlugin* const plugin = node.plugins.back().plugin.get();
            if (is_instrument && plugin != nullptr) {
                node.instrument_notes = std::make_unique<InstrumentNotes>(*plugin);
                node.midi_destination = MidiDestination{.instrument = plugin};
            }
        };
        // It plays the track's notes in place of a plugin Instrument (CV-10).
        const auto add_pitch_gate = [&](const PitchGateDevice& device) {
            node.pitch_gate = std::make_unique<PitchGateNode>(device);
            for (const PitchGateVoiceOutputs& voice : device.voices) {
                node.pitch_gate->lines.push_back({.pitch = dynamic_line_of(voice.pitch),
                                                  .gate = dynamic_line_of(voice.gate),
                                                  .velocity = dynamic_line_of(voice.velocity)});
            }
            node.midi_destination = MidiDestination{.pitch_gate = true};
        };
        // Those aimed at one output add their voltages, on any track (CV-20):
        // clamped once, after the sum.
        const auto add_cv_level = [&](const CvLevelDevice& device) {
            const std::ptrdiff_t line = line_of(device.output);
            if (line != PitchGateNode::no_line) {
                cv_lines_[static_cast<std::size_t>(line)].volts += device.level_volts;
            }
        };
        const auto add_clock = [&](const ClockDevice& device) {
            node.clocks.push_back(ClockNode{.id = device.id, .settings = device});
            ClockNode& clock = node.clocks.back();
            clock.line = dynamic_line_of(device.output);
            clock.reset_line = dynamic_line_of(device.reset_output);
            clock.run_line = dynamic_line_of(device.run_output);
        };
        for (const Device& device : track.devices) {
            std::visit(Overloaded{add_plugin, add_pitch_gate, add_cv_level, add_clock}, device);
        }
        // The chain's runs: consecutive plugins in one Sandbox (PLG-11).
        {
            const Sandbox* in = nullptr;
            for (PluginNode& plugin : node.plugins) {
                if (!plugin.runs()) {
                    continue;
                }
                if (in != nullptr && in != &plugin.plugin->sandbox()) {
                    ++node.plugin_runs;
                }
                if (in == nullptr) {
                    node.plugin_runs = 1;
                }
                in = &plugin.plugin->sandbox();
                plugin.run = node.plugin_runs - 1;
            }
        }
        // With an Instrument, the notes are for it alone (TRK-12).
        if (track.midi_output && track.instrument() == nullptr && track.pitch_gate() == nullptr) {
            // Where the track's output port is among the device's, if it is.
            const auto port = std::ranges::find(midi_ports, track.midi_output->port);
            if (port != midi_ports.end()) {
                node.midi_destination = MidiDestination{
                    .port = static_cast<std::int32_t>(port - midi_ports.begin()),
                    .channel = static_cast<std::uint8_t>(track.midi_output->channel - 1)};
            }
        }
        for (std::size_t scene = 0; scene < track.slots.size(); ++scene) {
            const Slot& slot = track.slots[scene];
            if (scene < scenes_.size()) {
                const bool is_midi = track.kind == TrackKind::midi;
                const bool filled = is_midi ? slot.midi_clip.has_value() : slot.clip.has_value();
                const bool active = is_midi ? slot.midi_clip && slot.midi_clip->active
                                            : slot.clip && slot.clip->active;
                const std::size_t index = is_midi ? node.midi_clips.size() : node.clips.size();
                scenes_[scene].entries.push_back(SceneEntry{
                    .track = next - 1,
                    .clip = !filled ? SceneEntry::stop : active ? index : SceneEntry::skip});
            }
            if (slot.midi_clip) {
                const MidiClip& clip = *slot.midi_clip;
                const LaunchQuantization quantization =
                    clip.launch_quantization.value_or(project.launch_quantization());
                node.midi_clips.push_back(MidiClipNode{
                    .id = clip.id,
                    .notes = clip.notes,
                    .start = clip.start,
                    .region_end = clip.region_end(),
                    .loop = clip.loop && clip.loop_end() > clip.loop_begin(),
                    .loop_begin = clip.loop_begin(),
                    .loop_end = clip.loop_end(),
                    .active = clip.active,
                    .launch_step = quantization.step(ticks_per_bar)});
            }
            if (slot.clip) {
                const LaunchQuantization quantization =
                    slot.clip->launch_quantization.value_or(project.launch_quantization());
                const AudioClip& clip = *slot.clip;
                if (clip.offline()) {
                    // A clip whose media is away plays silence (AUD-50): a
                    // clip like any other, so it launches, stops and is
                    // replaced as one, over a shared buffer of silence made
                    // here, not on the audio thread (RT-1).
                    const std::shared_ptr<const AudioData>& silence = offline_silence();
                    node.clips.push_back(ClipNode{
                        .id = clip.id,
                        .audio = silence,
                        .settings = {.start = 0,
                                     .end = silence->frames(),
                                     .gain = 1.0,
                                     .declick = false,
                                     .stretch = nullptr},
                        .plan = nullptr,
                        .active = clip.active,
                        .launch_step = quantization.step(ticks_per_bar)});
                    continue;
                }
                // The clip's region is in frames of its file; the audio the
                // graph plays may be at another rate.
                const auto audio = select(clip.audio);
                const AudioData& played = *audio;
                const auto frames_here = [&](std::size_t frames) {
                    return frames_at_rate(frames, clip.audio->sample_rate(), played.sample_rate(),
                                          played.frames());
                };
                // A stretched clip plays by its Anchors, in ticks (AUD-11).
                std::shared_ptr<const StretchPlan> plan;
                if (clip.stretch && !clip.anchors.empty()) {
                    const Tick end = clip.region_end_tick();
                    const Tick loop_start = clip.loop_start.value_or(clip.start_tick);
                    const Tick loop_length = clip.loop_length.value_or(end - loop_start);
                    const bool loops = clip.loop && loop_length > 0;
                    plan = std::make_shared<const StretchPlan>(StretchPlan{
                        .stretchers = clip.stretch_mode == StretchMode::high_quality && stretchers
                                          ? stretchers(track.id,
                                                       {.scale = clip.sounding_pitch_scale(),
                                                        .preserve_formants =
                                                            clip.sounding_pitch_scale() != 1.0
                                                            && clip.preserve_formants})
                                          : nullptr,
                        .map = AnchorMap(clip.anchors,
                                         static_cast<double>(played.sample_rate())
                                             / static_cast<double>(clip.audio->sample_rate()),
                                         frames_per_tick(played.sample_rate(), clip.source_tempo)),
                        .start_tick = static_cast<double>(clip.start_tick),
                        .end_tick = static_cast<double>(end),
                        .loop = loops,
                        .loop_start_tick = static_cast<double>(loop_start),
                        .loop_end_tick = static_cast<double>(loop_start + loop_length),
                        .pitch_scale = clip.sounding_pitch_scale()});
                }
                node.clips.push_back(ClipNode{
                    .id = clip.id,
                    .audio = audio,
                    .settings = {.start = frames_here(clip.start),
                                 .end = frames_here(clip.region_end()),
                                 .gain = db_to_gain(clip.gain_db),
                                 .declick = clip.declick,
                                 .stretch = plan.get()},
                    .plan = plan,
                    .active = clip.active,
                    .launch_step = quantization.step(ticks_per_bar)});
            }
        }
    }
    // The LFOs, and the Offsets that their tracks' volumes take from them.
    for (const Track& track : project.tracks()) {
        for (const Lfo& lfo : track.modulators) {
            lfos_.push_back(LfoNode{.id = lfo.id, .rate_hz = lfo.rate_hz, .phase = 0.0, .values = {}});
        }
    }
    for (const ModulationAmount& amount : project.amounts()) {
        const auto* volume = std::get_if<TrackVolumeDestination>(&amount.destination);
        const auto lfo = std::find_if(lfos_.begin(), lfos_.end(),
                                      [&amount](const LfoNode& node) { return node.id == amount.source; });
        TrackNode* node = volume != nullptr ? find(volume->track) : nullptr;
        if (node != nullptr && lfo != lfos_.end()) {
            node->volume_offsets.push_back(
                VolumeOffset{.id = amount.id,
                             .lfo = static_cast<std::size_t>(lfo - lfos_.begin()),
                             .strength = amount.strength,
                             .strength_ramp = {}});
        }
    }
    set_mixer(project);

    // Once every CV level is added. A held test level is raw; otherwise the
    // output is asked for the voltage that its calibration turns into the
    // requested one (CV-3).
    for (CvLine& line : cv_lines_) {
        line.sample = line.sample_for(line.volts, line.clipping);
    }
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
            if (track.kind == TrackKind::midi) {
                if (entry.clip == SceneEntry::stop) {
                    if (at_once) {
                        track.midi_player.stop();
                    } else {
                        track.midi_player.stop_at(boundary);
                    }
                } else {
                    const ClipId clip = track.midi_clips[entry.clip].id;
                    if (at_once) {
                        track.midi_player.launch(clip);
                    } else {
                        track.midi_player.launch_at(clip, boundary);
                    }
                }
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

namespace {

// The volume's part of taking a track over (RT-2), after its gains: the
// travel and the Offsets' strengths go on where they were, and a track whose
// volume starts or stops being modulated moves the fader's volume into or out
// of its gains, so the sound does not step. A new Offset comes in from 0.
// (An Offset taken away does step: this graph no longer holds it.)
void take_volume_over(TrackNode& track, const TrackNode& old) noexcept EVENFLOW_REALTIME
{
    const bool modulated = !track.volume_offsets.empty();
    const bool was_modulated = !old.volume_offsets.empty();
    if (modulated && was_modulated) {
        track.volume_travel = old.volume_travel;
    } else if (modulated) {
        const double gain = old.mixer.gain.load(std::memory_order_relaxed);
        const double factor = gain > 0.0 ? 1.0 / gain : 0.0;
        track.left_gain.scale(factor);
        track.right_gain.scale(factor);
    } else if (was_modulated) {
        const double volume = volume_gain_at(old.volume_travel.value());
        track.left_gain.scale(volume);
        track.right_gain.scale(volume);
    }
    for (VolumeOffset& offset : track.volume_offsets) {
        offset.strength_ramp.set_target(0.0, 0);
        for (const VolumeOffset& before : old.volume_offsets) {
            if (before.id == offset.id) {
                offset.strength_ramp = before.strength_ramp;
            }
        }
    }
    if (modulated) {
        track.published_volume_db.store(old.published_volume_db.load(std::memory_order_relaxed),
                                        std::memory_order_relaxed);
    }
}

} // namespace

void RenderGraph::take_over_from(RenderGraph& previous, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        if (TrackNode* old = previous.find(track.id)) {
            track.player = old->player;
            old->player = TrackPlayer{};
            track.midi_player = old->midi_player;
            old->midi_player = MidiPlayer{};
            track.left_gain = old->left_gain;
            track.right_gain = old->right_gain;
            take_volume_over(track, *old);
            track.meter = old->meter;
            track.level.take_over_from(old->level);
            if (track.instrument_notes && old->instrument_notes
                && track.instrument_notes->play(old->midi_destination.instrument)) {
                *track.instrument_notes = *old->instrument_notes;
            }
            // The held notes, the gate and its retrigger countdown go on, so
            // an edit does not cut a note that is held (RT-2).
            if (track.pitch_gate && old->pitch_gate) {
                track.pitch_gate->voices.take_over_from(old->pitch_gate->voices);
            }
            // A pulse in progress goes on to its end (RT-2).
            for (ClockNode& clock : track.clocks) {
                for (const ClockNode& before : old->clocks) {
                    if (before.id == clock.id) {
                        clock.take_over_from(before);
                    }
                }
            }
            // The instances are this graph's to run now. If none of them is,
            // and an Instrument was playing, that fades out in the old graph.
            bool shared = false;
            for (PluginNode& plugin : track.plugins) {
                for (const PluginNode& before : old->plugins) {
                    if (before.id == plugin.id) {
                        plugin.reported = before.reported;
                    }
                    shared = shared || (before.plugin && before.plugin == plugin.plugin);
                }
            }
            old->leaving = old->instrument_notes && !shared;
            old->plugins_live = old->leaving;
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
    for (LfoNode& lfo : lfos_) {
        for (const LfoNode& old : previous.lfos_) {
            if (old.id == lfo.id) {
                lfo.phase = old.phase;
            }
        }
    }
    for (CvLine& line : cv_lines_) {
        for (const CvLine& old : previous.cv_lines_) {
            if (old.channel == line.channel && (line.clipping || line.dynamic)) {
                line.reported = old.reported;
            }
            if (old.channel == line.channel && line.dynamic && old.dynamic) {
                line.clip_hold = old.clip_hold;
                line.dynamic_clipping.store(old.dynamic_clipping.load(std::memory_order_relaxed),
                                            std::memory_order_relaxed);
            }
        }
    }
    // Tracks the edit removed fade out in the old graph.
    for (TrackNode& old : previous.tracks()) {
        if (old.instrument_notes && find(old.id) == nullptr) {
            old.leaving = true;
        }
        old.player.stop(fade_frames);
        old.midi_player.stop();
        // A track the edit removed ends its previewed notes where they began.
        old.midi_player.end_previews();
    }
}

} // namespace evenflow::engine
