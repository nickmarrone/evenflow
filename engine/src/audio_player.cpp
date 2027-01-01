// SPDX-License-Identifier: AGPL-3.0-or-later

#include "audio_player.hpp"

#include "high_quality_voice.hpp"
#include "slice_voice.hpp"
#include "spin_pause.hpp"

#include <evenflow/engine/lfo.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace evenflow::engine {
namespace {

// Getting a clip in Smooth ready (prepare()): about how many steps it
// takes, and the most frames between two.
constexpr std::size_t expected_steps = 12;
constexpr std::size_t longest_between_steps = 1'500;

// A stretched voice (Tape, AUD-30): it moves through the clip by
// `ticks_per_frame` a frame, and each frame plays the audio the Anchors put at
// that tick, read at a fractional position. It loops by going back from the
// loop's end to its start, keeping the fraction of a tick, so the loop never
// drifts however long it runs. Where it runs at exactly its own speed it
// plays the file's whole frames instead (AUD-32), crossfading between the two
// over `fade_frames` (Voice::direct).
void render_stretched(Voice& voice, double* left, double* right, std::size_t frames,
                      std::size_t fade_frames, const Pace& pace) noexcept EVENFLOW_REALTIME
{
    const double ticks_per_frame = pace.now();
    const StretchPlan& plan = *voice.plan;
    const AudioData& audio = *voice.audio;
    const float* source_left = audio.channel(0).data();
    const float* source_right = audio.channel(audio.channel_count() - 1).data();
    const auto size = voice.reads_nothing ? 0 : static_cast<std::ptrdiff_t>(audio.frames());
    const std::size_t count = voice.fade_length != 0 ? std::min(frames, voice.fade_left) : frames;

    // The position is `tick` plus `elapsed` frames at `rate`, one product
    // rather than a sum of many, so it stays exact however long the clip
    // plays; a change of tempo, or a loop, starts a new base.
    if (voice.rate == 0.0) {
        // The first render: at its own speed, it plays the file from the start.
        voice.start_direct(
            at_own_speed(ticks_per_frame,
                         plan.map.own_frames_per_tick_at(voice.tick, voice.anchor_hint)),
            plan.map.own_frame_at(voice.tick, voice.anchor_hint), fade_frames);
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
            at_own_speed(voice.rate, plan.map.own_frames_per_tick_at(tick, voice.anchor_hint)),
            plan.map.own_frame_at(tick, voice.anchor_hint), fade_frames, read);
        if (direct != 0.0) {
            read = read_round(plan, size, read);
        }
        const double gain = voice.next_gain(voice.rate);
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
// it once its audio, its end or its fade has run out. What it reads is there.
void render_what_is_there(Voice& voice, double* left, double* right, std::size_t frames,
                  std::size_t fade_frames, const Pace& pace) noexcept EVENFLOW_REALTIME
{
    if (voice.plan != nullptr) {
        if (voice.stretcher != nullptr) {
            render_high_quality(voice, left, right, frames, fade_frames, pace);
        } else if (voice.plan->slices != nullptr) {
            render_slices(voice, left, right, frames, fade_frames, pace);
        } else {
            render_stretched(voice, left, right, frames, fade_frames, pace);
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

    const bool between_edges = voice.position - voice.start >= voice.fade_in
                               && voice.position + count + voice.fade_out <= voice.end;
    if (voice.reads_nothing) {
        for (std::size_t n = 0; n < count; ++n) {
            (void)voice.next_gain(1.0);
        }
    } else if (between_edges && voice.gain_stands_for(static_cast<double>(count))) {
        // As below, in the middle of a clip, where most blocks are.
        const double gain = voice.gain;
        const float* const from_left = source_left + voice.position;
        const float* const from_right = source_right + voice.position;
        for (std::size_t n = 0; n < count; ++n) {
            left[n] += gain * static_cast<double>(from_left[n]);
            right[n] += gain * static_cast<double>(from_right[n]);
        }
        voice.since += static_cast<double>(count);
    } else {
        for (std::size_t n = 0; n < count; ++n) {
            const std::size_t frame = voice.position + n;
            const double gain = voice.edge_gain(frame) * voice.next_gain(1.0);
            left[n] += gain * static_cast<double>(source_left[frame]);
            right[n] += gain * static_cast<double>(source_right[frame]);
        }
    }
    voice.position += count;

    // Without a loop, a clip stops at its end (AUD-40).
    if (voice.position >= end || (voice.fade_length != 0 && voice.fade_left == 0)) {
        voice = Voice{};
    }
}

// How much is asked for ahead of what plays (DSK-6), and of a clip that is yet to start, in
// seconds as it is heard.
constexpr double asked_ahead = 1.5;
constexpr double begins_with = 0.35;

// What `voice` reads around a place: the frames that interpolation takes on either side.
constexpr std::ptrdiff_t beside = 4;

// What of the audio lies between two ticks of a clip that `plan` plays, `from` inside its loop.
FrameSpans between(const StretchPlan& plan, std::size_t size, double from,
                   double to) noexcept EVENFLOW_REALTIME
{
    std::size_t hint = 0;
    const auto frames = [&](double first, double last) noexcept EVENFLOW_REALTIME {
        const double begin = std::min(plan.map.frame_at(first, hint),
                                      plan.map.own_frame_at(first, hint));
        const double end = std::max(plan.map.frame_at(last, hint),
                                    plan.map.own_frame_at(last, hint));
        const auto inside = [size](double frame, std::ptrdiff_t by) noexcept EVENFLOW_REALTIME {
            const double most = static_cast<double>(size);
            const auto whole = static_cast<std::ptrdiff_t>(std::clamp(frame, 0.0, most)) + by;
            return static_cast<std::size_t>(
                std::clamp<std::ptrdiff_t>(whole, 0, static_cast<std::ptrdiff_t>(size)));
        };
        return FrameSpan{.first = inside(begin, -beside), .end = inside(end, beside)};
    };
    if (plan.loop && to > plan.loop_end_tick) {
        const double again = plan.loop_start_tick + (to - plan.loop_end_tick);
        return {frames(from, plan.loop_end_tick),
                frames(plan.loop_start_tick, std::min(again, plan.loop_end_tick)),
                {}};
    }
    return {frames(from, plan.loop ? to : std::min(to, std::max(from, plan.end_tick))), {}, {}};
}

void ask(const DiskSound& sound, const FrameSpans& spans, bool now) noexcept EVENFLOW_REALTIME
{
    for (const FrameSpan& span : spans) {
        sound.want(span.first, span.end, now);
    }
}

} // namespace

FrameSpans read_next(const Voice& voice, std::size_t frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME
{
    if (voice.plan == nullptr) {
        return {FrameSpan{.first = voice.position, .end = std::min(voice.position + frames, voice.end)},
                {},
                {}};
    }
    const double from = stretched_tick(voice);
    if (voice.plan->slices != nullptr) {
        return slices_between(*voice.plan, voice.audio->frames(), &voice, from,
                              from + static_cast<double>(frames) * pace.now(), frames,
                              pace.groove());
    }
    return between(*voice.plan, voice.audio->frames(), from,
                   from + static_cast<double>(frames) * pace.now());
}

FrameSpans read_first(const AudioClipNode& clip, const Into& into, std::size_t frames,
                      const Pace& pace) noexcept EVENFLOW_REALTIME
{
    if (const StretchPlan* const plan = clip.settings.stretch) {
        double from = plan->start_tick + into.ticks;
        if (plan->loop && from >= plan->loop_end_tick) {
            from = plan->loop_start_tick
                   + std::fmod(from - plan->loop_start_tick,
                               plan->loop_end_tick - plan->loop_start_tick);
        }
        if (plan->slices != nullptr) {
            return slices_between(*plan, clip.audio->frames(), nullptr, from,
                                  from + static_cast<double>(frames) * pace.now(), frames,
                                  pace.groove());
        }
        FrameSpans spans = between(*plan, clip.audio->frames(), from,
                                   from + static_cast<double>(frames) * pace.now());
        if (plan->stretchers != nullptr && into.part_way()) {
            // Its stretcher is fed what comes before that, too.
            spans[0].first -= std::min<std::size_t>(spans[0].first, clip.audio->sample_rate() / 4);
        }
        return spans;
    }
    const std::size_t first = clip.settings.start + into.frames;
    return {FrameSpan{.first = first, .end = std::min(first + frames, clip.settings.end)}, {}, {}};
}

void want_first(const AudioClipNode& clip, const Into& into, std::size_t frames,
                const Pace& pace) noexcept EVENFLOW_REALTIME
{
    const DiskSound* const sound = clip.audio != nullptr ? clip.audio->disk() : nullptr;
    if (sound != nullptr) {
        ask(*sound, read_first(clip, into, frames, pace), false);
    }
}

HeldSpans::HeldSpans(const DiskSound* sound, const FrameSpans& spans) noexcept EVENFLOW_REALTIME
    : HeldSpans(sound, spans, false)
{
}

HeldSpans::HeldSpans(const DiskSound* sound, const FrameSpans& spans, bool waits) noexcept
    EVENFLOW_REALTIME : sound_(sound),
                        spans_(spans)
{
    if (sound_ == nullptr) {
        return;
    }
    holds_ = hold();
    while (!holds_ && waits && !sound_->failed()) {
        // Only what is asked for now and then: the reader takes note of it each time.
        ask(*sound_, spans_, true);
        for (int n = 0; n < 1'000; ++n) {
            spin_pause();
        }
        holds_ = hold();
    }
    if (!holds_) {
        sound_ = nullptr;
    }
}

bool HeldSpans::hold() const noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < spans_.size(); ++n) {
        if (!sound_->hold(spans_[n].first, spans_[n].end)) {
            while (n != 0) {
                --n;
                sound_->release(spans_[n].first, spans_[n].end);
            }
            return false;
        }
    }
    return true;
}

HeldSpans::~HeldSpans() noexcept EVENFLOW_REALTIME
{
    if (sound_ != nullptr) {
        for (const FrameSpan& span : spans_) {
            sound_->release(span.first, span.end);
        }
    }
}

void AudioPlayer::render_voice(Voice& voice, double* left, double* right, std::size_t frames,
                               std::size_t fade_frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME
{
    if (voice.audio == nullptr || frames == 0) {
        return;
    }
    const DiskSound* const sound = voice.audio->disk();
    if (sound == nullptr) {
        render_what_is_there(voice, left, right, frames, fade_frames, pace);
        return;
    }
    // What it needs now and, should what comes then not be there, to fade out with.
    const FrameSpans now = read_next(voice, frames + fade_frames, pace);
    ask(*sound, now, true);
    ask(*sound,
        read_next(voice, static_cast<std::size_t>(asked_ahead * voice.audio->sample_rate()), pace),
        false);
    voice.waits = waits_for_disk_;
    if (const HeldSpans held(sound, now, voice.waits); held) {
        voice.lacks = false;
        render_what_is_there(voice, left, right, frames, fade_frames, pace);
        return;
    }
    if (!voice.lacks) {
        voice.lacks = true;
        voice.lacking = std::min(voice.lacking, fade_frames);
        voice.lack_length = std::max<std::size_t>(fade_frames, 1);
        ++times_lacking_;
    }
    std::size_t sounds = std::min(frames, voice.lack_length - std::min(voice.lacking, voice.lack_length));
    {
        const HeldSpans held(sound, read_next(voice, sounds, pace));
        if (!held) {
            sounds = 0;
        }
        if (sounds != 0) {
            render_what_is_there(voice, left, right, sounds, fade_frames, pace);
        }
    }
    if (voice.audio != nullptr && sounds < frames) {
        // Its place moves on in silence.
        voice.lacking = voice.lack_length;
        voice.reads_nothing = true;
        render_what_is_there(voice, left + sounds, right + sounds, frames - sounds, fade_frames,
                             pace.further(sounds));
        voice.reads_nothing = false;
    }
}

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

double read_round(const StretchPlan& plan, std::ptrdiff_t size, double read) noexcept
    EVENFLOW_REALTIME
{
    if (!plan.loop || (read >= 0.0 && read < static_cast<double>(size))) {
        return read;
    }
    std::size_t hint = 0;
    const double length = plan.map.own_frame_at(plan.loop_end_tick, hint)
                          - plan.map.own_frame_at(plan.loop_start_tick, hint);
    return read < 0.0 ? read + length : read - length;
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

double EdgeFades::gain_at(double since) const noexcept EVENFLOW_REALTIME
{
    double gain = 1.0;
    if (in > 0.0 && since < in) {
        gain = Bend(in_curve).of(std::max(since, 0.0) / in);
    }
    if (const double left = total - since; out > 0.0 && left < out) {
        gain *= Bend(out_curve).of(std::max(left, 0.0) / out);
    }
    return gain;
}

double Voice::next_moving_gain(double by) noexcept EVENFLOW_REALTIME
{
    if (gain_left != 0) {
        gain += gain_step;
        if (--gain_left == 0) {
            gain = gain_target;
        }
    }
    double now = gain;
    if (lacks) {
        lacking = std::min(lacking + 1, lack_length);
    } else if (lacking != 0) {
        --lacking;
    }
    if (lacking != 0) {
        now *= 1.0 - static_cast<double>(lacking) / static_cast<double>(lack_length);
    }
    if (fades.in > 0.0 || fades.out > 0.0) {
        now *= fades.gain_at(since);
    }
    since += by;
    const auto part = [](std::size_t left, std::size_t length) noexcept EVENFLOW_REALTIME {
        return static_cast<double>(left) / static_cast<double>(length);
    };
    if (fade_length != 0) {
        // A straight line from full level down to silence: the gain steps
        // down by 1 / fade_length a frame, and the last frame is silent.
        --fade_left;
        const double left = part(fade_left, fade_length);
        now *= goes_at_equal_power ? std::sin(0.5 * std::numbers::pi * left) : left;
    }
    if (come_left != 0) {
        --come_left;
        const double left = part(come_left, come_length);
        now *= comes_at_equal_power ? std::cos(0.5 * std::numbers::pi * left) : 1.0 - left;
    }
    return now;
}

void Voice::take_fades(const EdgeFades& now, double at, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    const double before = fades.gain_at(since);
    fades = now;
    since = at;
    const double after = fades.gain_at(since);
    if (after > 0.0 && after != before) {
        // The change goes into the clip's gain, which then goes back.
        const double target = gain_target;
        gain *= before / after;
        gain_target = gain;
        gain_left = 0;
        set_gain_target(target, frames);
    }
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

void AudioPlayer::start(ClipId id, const AudioClipNode& node, std::size_t fade_frames,
                        Into into, const TakeOver& over) noexcept EVENFLOW_REALTIME
{
    // Far less than a frame, and far more than the rounding in the two; or about a frame,
    // which a clock source's tempo can make it differ by from one block to the next.
    const double same_place = into.resumes ? 4.0 : 1.0e-3;
    const bool part_way = into.part_way();
    // Part way in it is in the middle of its sound, which must not step.
    const auto fade_in = [&]() noexcept EVENFLOW_REALTIME {
        playing_.fades = node.settings.fades;
        playing_.since =
            node.settings.stretch != nullptr ? into.ticks : static_cast<double>(into.frames);
        if (over.done < over.frames) {
            playing_.come_length = over.frames;
            playing_.come_left = over.frames - over.done;
            playing_.comes_at_equal_power = over.equal_power;
        }
        if (part_way) {
            const double gain = playing_.gain_target;
            playing_.gain = 0.0;
            playing_.gain_target = 0.0;
            playing_.set_gain_target(gain, fade_frames);
        }
    };
    const AudioData* const audio = node.audio.get();
    const ClipSettings& settings = node.settings;
    const bool may_wait = part_way && !into.resumes && !waits_for_disk_ && audio != nullptr
                          && audio->disk() != nullptr;
    if (may_wait && goes_over()) {
        clear_voice(playing_); // nobody has heard it yet
    } else {
        const bool sounded = playing_.audio != nullptr;
        Voice& last = stop(fade_frames, over);
        if (may_wait && sounded) {
            last.stays = true;
            goes_over_within_ = audio->sample_rate() / 2;
        }
    }
    const auto ready = std::ranges::find_if(prepared_, [&](const Prepared& prepared) noexcept {
        return prepared.voice.audio != nullptr && prepared.voice.clip == id
               && prepared.voice.audio == audio && prepared.voice.plan == settings.stretch
               && std::abs(prepared.into - into.ticks) < same_place;
    });
    if (ready != prepared_.end()) {
        playing_ = std::exchange(*ready, Prepared{}).voice;
        playing_.gain = settings.gain * level_;
        playing_.gain_target = settings.gain * level_;
        fade_in();
        return;
    }
    drop_prepared();
    if (settings.stretch != nullptr && audio != nullptr) {
        // From the clip's start marker, in ticks (AUD-40).
        const double tick = settings.stretch->start_tick + into.ticks;
        if (part_way && !settings.stretch->loop && tick >= settings.stretch->end_tick) {
            return;
        }
        playing_ = Voice{.audio = audio,
                         .clip = id,
                         .gain = settings.gain * level_,
                         .gain_target = settings.gain * level_,
                         .plan = settings.stretch,
                         .tick = tick};
        playing_.tick = stretched_tick(playing_); // inside the loop
        fade_in();
        // In Smooth, from silence, so it starts on this sample (AUD-34); part way
        // in, from what comes before.
        if (settings.stretch->stretchers != nullptr) {
            if (Stretcher* stretcher = settings.stretch->stretchers->take()) {
                start_high_quality(playing_, *stretcher, tick, part_way);
            }
        }
        return;
    }
    const std::size_t frames = audio != nullptr ? audio->frames() : 0;
    const std::size_t end = std::min(settings.end, frames);
    const std::size_t first = std::min(settings.start, end);
    if (part_way && into.frames >= end - first) {
        return;
    }
    // The fades go where playback starts or ends inside the file: the file's
    // own edges play as stored (AUD-32).
    playing_ = Voice{.audio = audio,
                     .clip = id,
                     .position = first + into.frames,
                     .start = first,
                     .end = end,
                     .fade_in = settings.declick_in && first > 0 ? fade_frames : 0,
                     .fade_out = settings.declick_out && end < frames ? fade_frames : 0,
                     .gain = settings.gain * level_,
                     .gain_target = settings.gain * level_};
    fade_in();
}

void AudioPlayer::prepare(std::size_t place, ClipId id, const AudioClipNode& node,
                          std::size_t frames, std::size_t lead, const Pace& pace,
                          Into into) noexcept EVENFLOW_REALTIME
{
    Prepared& prepared = prepared_[place];
    const AudioData* const audio = node.audio.get();
    const StretchPlan* const plan = node.settings.stretch;
    if (prepared.clip != id) {
        drop_prepared(place);
    }
    prepared.clip = id;
    prepared.sound = audio != nullptr ? audio->disk() : nullptr;
    if (prepared.sound != nullptr) {
        prepared.begins = read_first(
            node, into, static_cast<std::size_t>(begins_with * audio->sample_rate()), pace);
        ask(*prepared.sound, prepared.begins, true);
    }
    if (audio == nullptr || plan == nullptr || plan->stretchers == nullptr) {
        if (prepared.voice.audio != nullptr) {
            clear_voice(prepared.voice);
        }
        prepared.steps = 0;
        return; // nothing else to get ready
    }
    if (!has_sound(place)) {
        prepared.steps = std::max<std::size_t>(prepared.steps, 1);
        return; // its stretcher would be fed silence
    }
    // The steps are spread over the time there is, and no further apart than this:
    // ready early, the clip can start early if the Transport jumps to it.
    const auto apart = [&]() noexcept EVENFLOW_REALTIME {
        return std::clamp<std::size_t>(lead / std::max<std::size_t>(prepared.steps, 1), 1,
                                       longest_between_steps);
    };
    if (prepared.voice.audio != audio || prepared.voice.clip != id || prepared.voice.plan != plan) {
        if (prepared.voice.audio != nullptr) {
            clear_voice(prepared.voice);
        }
        prepared.steps = expected_steps;
        Stretcher* const stretcher = plan->stretchers->take();
        if (stretcher == nullptr) {
            return;
        }
        prepared.voice = Voice{.audio = audio, .clip = id, .plan = plan};
        prepared.voice.waits = waits_for_disk_;
        start_high_quality(prepared.voice, *stretcher, plan->start_tick + into.ticks,
                           into.part_way());
        prepared.into = into.ticks;
        // A Scene's clips are all asked for at once: each starts at a moment of its
        // own, so that their steps fall in different blocks.
        constexpr std::uint64_t golden = 0x9e37'79b9'7f4a'7c15U;
        const std::uint64_t moment = (static_cast<std::uint64_t>(id) * golden) >> 32U;
        prepared.wait = static_cast<std::size_t>((moment * apart()) >> 32U);
    }
    while (prepared.steps != 0 && prepared.wait < frames) {
        if (prepare_high_quality(prepared.voice, frames, pace)) {
            prepared.steps = 0; // ready
            return;
        }
        prepared.steps = std::max<std::size_t>(prepared.steps - 1, 1);
        prepared.wait += apart();
    }
    prepared.wait -= std::min(prepared.wait, frames);
}

void AudioPlayer::drop_prepared(std::size_t place) noexcept EVENFLOW_REALTIME
{
    if (Voice& voice = prepared_[place].voice; voice.audio != nullptr) {
        clear_voice(voice);
    }
    prepared_[place] = Prepared{};
}

bool AudioPlayer::has_sound(std::size_t place) const noexcept EVENFLOW_REALTIME
{
    if (waits_for_disk_) {
        return true; // it is waited for when it starts
    }
    const Prepared& prepared = prepared_[place];
    return prepared.sound == nullptr
           || static_cast<bool>(HeldSpans(prepared.sound, prepared.begins));
}

void AudioPlayer::drop_prepared() noexcept EVENFLOW_REALTIME
{
    for (std::size_t place = 0; place < most_prepared; ++place) {
        drop_prepared(place);
    }
}

void AudioPlayer::follow_prepared(std::size_t place, const AudioClipNode& clip) noexcept
    EVENFLOW_REALTIME
{
    Voice& voice = prepared_[place].voice;
    if (prepared_[place].sound != (clip.audio != nullptr ? clip.audio->disk() : nullptr)) {
        drop_prepared(place);
        return;
    }
    if (voice.audio == nullptr) {
        return;
    }
    const StretchPlan* const plan = clip.settings.stretch;
    if (voice.audio == clip.audio.get() && plan != nullptr
        && voice.stretcher->pool == plan->stretchers.get()
        && voice.plan->start_tick == plan->start_tick
        && voice.plan->end_tick == plan->end_tick && voice.plan->plays_as(*plan)) {
        voice.plan = plan;
    } else {
        drop_prepared(place);
    }
}

void AudioPlayer::follow(const AudioClipNode& clip, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    Voice& voice = playing_;
    const ClipSettings& settings = clip.settings;
    if (voice.audio != nullptr && voice.audio == clip.turned
        && (voice.plan != nullptr) == (settings.stretch != nullptr)) {
        turn_round(clip, fade_frames);
        return;
    }
    if (voice.audio != nullptr && voice.audio == clip.from_memory && voice.plan != nullptr
        && settings.stretch != nullptr) {
        crossfade_playing(clip, stretched_tick(voice), fade_frames);
        return;
    }
    // A clip with other audio than when it started stops, and fades out; so does
    // one that has become stretched, or no longer is.
    if (voice.audio != clip.audio.get()
        || (voice.plan != nullptr) != (settings.stretch != nullptr)) {
        stop(fade_frames);
        return;
    }
    if (voice.plan != nullptr) {
        // Another Stretch mode (or the stretchers of another device rate):
        // the clip crossfades into itself, played the new way (AUD-30). So
        // does a clip in Smooth with other Anchors or another loop: its
        // stretcher already holds audio from where the old ones put it. In Slices, one that is
        // cut otherwise.
        const StretcherPool* has = voice.stretcher != nullptr ? voice.stretcher->pool : nullptr;
        const SlicePlan* const cut = voice.plan->slices.get();
        const SlicePlan* const now_cut = settings.stretch->slices.get();
        const bool as_cut = cut == now_cut
                            || (cut != nullptr && now_cut != nullptr && *cut == *now_cut
                                && voice.plan->pitch_scale == settings.stretch->pitch_scale);
        if (has != settings.stretch->stretchers.get() || !as_cut
            || (voice.stretcher != nullptr && !voice.plan->plays_as(*settings.stretch))) {
            crossfade_playing(clip, stretched_tick(voice), fade_frames);
            return;
        }
        // Moves on through the clip with its new Anchors, region and loop; the
        // plan belongs to the graph now in play.
        voice.plan = settings.stretch;
        voice.set_gain_target(settings.gain * level_, fade_frames);
        voice.take_fades(settings.fades, voice.since, fade_frames);
        return;
    }
    const std::size_t frames = voice.audio->frames();
    const std::size_t new_end = std::min(settings.end, frames);
    const std::size_t new_fade_out = settings.declick_out && new_end < frames ? fade_frames : 0;
    if (new_end != voice.end || new_fade_out != voice.fade_out) {
        if (new_end <= voice.position + 1) {
            // The end is now behind the clip (or on its next frame): fade
            // out where it is and play on past the old end while doing so.
            voice.end = frames;
            voice.fade_out = 0;
            stop(fade_frames);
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
    voice.set_gain_target(settings.gain * level_, fade_frames);
    voice.take_fades(settings.fades,
                     static_cast<double>(voice.position)
                         - static_cast<double>(std::min(settings.start, voice.position)),
                     fade_frames);
}

void AudioPlayer::set_since(double ticks, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    if (playing_.plan != nullptr) {
        playing_.take_fades(playing_.fades, ticks, fade_frames);
    }
}

Voice& AudioPlayer::stop(std::size_t fade_frames, const TakeOver& over) noexcept EVENFLOW_REALTIME
{
    for (Voice& voice : fading_) {
        voice.stays = false;
    }
    if (playing_.audio == nullptr) {
        return fading_[0];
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
    slot->goes_at_equal_power = false;
    if (over.done < over.frames) {
        slot->fade_length = over.frames;
        slot->fade_left = over.frames - over.done;
        slot->goes_at_equal_power = over.equal_power;
    }
    playing_ = Voice{};
    return *slot;
}

void AudioPlayer::turn_round(const AudioClipNode& clip, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    const Voice old = playing_;
    const ClipSettings& settings = clip.settings;
    if (const StretchPlan* const plan = settings.stretch) {
        // As far in as it is. Of a loop this knows how far into a pass, which is enough.
        double into = stretched_tick(old) - old.plan->start_tick;
        if (into < 0.0 && plan->loop) {
            const double pass = plan->loop_end_tick - plan->loop_start_tick;
            into += std::ceil(-into / pass) * pass;
        }
        crossfade_playing(clip, plan->start_tick + into, fade_frames);
        return;
    }
    stop(fade_frames);
    const std::size_t frames = clip.audio->frames();
    const std::size_t end = std::min(settings.end, frames);
    const std::size_t start = std::min(settings.start, end);
    const std::size_t position = start + (old.position - std::min(old.position, old.start));
    if (position >= end) {
        return;
    }
    playing_ = Voice{.audio = clip.audio.get(),
                     .clip = old.clip,
                     .position = position,
                     .start = start,
                     .end = end,
                     .fade_out = settings.declick_out && end < frames ? fade_frames : 0,
                     .gain = 0.0,
                     .gain_target = 0.0};
    playing_.fades = settings.fades;
    playing_.since = old.since;
    playing_.set_gain_target(settings.gain * level_, fade_frames);
}

void AudioPlayer::crossfade_playing(const AudioClipNode& clip, double tick,
                                    std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    const Voice old = playing_;
    const ClipSettings& settings = clip.settings;
    stop(fade_frames);
    playing_ = Voice{.audio = clip.audio.get(),
                     .clip = old.clip,
                     .gain = 0.0,
                     .gain_target = 0.0,
                     .plan = settings.stretch,
                     .tick = tick};
    playing_.fades = settings.fades;
    playing_.since = old.since;
    playing_.come_length = old.come_length;
    playing_.come_left = old.come_left;
    playing_.comes_at_equal_power = old.comes_at_equal_power;
    playing_.set_gain_target(settings.gain * level_, fade_frames);
    if (settings.stretch->stretchers != nullptr) {
        Stretcher* stretcher = settings.stretch->stretchers->take();
        if (stretcher == nullptr) {
            // What sounds goes before what is yet to.
            drop_prepared();
            stretcher = settings.stretch->stretchers->take();
        }
        if (stretcher != nullptr) {
            // Led in by the audio before `tick`, as it was playing.
            start_high_quality(playing_, *stretcher, tick, true);
        }
    }
}

void AudioPlayer::wait_to_go_over(std::size_t frames, std::size_t fade_frames,
                                  const Pace& pace) noexcept EVENFLOW_REALTIME
{
    const bool there =
        playing_.audio == nullptr
        || static_cast<bool>(HeldSpans(playing_.audio->disk(),
                                       read_next(playing_, frames + fade_frames, pace)));
    if (there || goes_over_within_ == 0) {
        if (!there) {
            ++times_lacking_;
        }
        for (Voice& voice : fading_) {
            voice.stays = false;
        }
        return;
    }
    goes_over_within_ -= std::min(goes_over_within_, frames);
    // It is not heard, but moves on, and fades in once it is there.
    playing_.lacks = true;
    playing_.lack_length = std::max<std::size_t>(fade_frames, 1);
    playing_.lacking = playing_.lack_length;
}

void AudioPlayer::render(double* left, double* right, std::size_t frames,
                         std::size_t fade_frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME
{
    if (goes_over()) {
        wait_to_go_over(frames, fade_frames, pace);
    }
    render_voice(playing_, left, right, frames, fade_frames, pace);
    for (Voice& voice : fading_) {
        if (!voice.stays) {
            render_voice(voice, left, right, frames, fade_frames, pace);
            continue;
        }
        const std::size_t length = std::exchange(voice.fade_length, 0);
        render_voice(voice, left, right, frames, fade_frames, pace);
        if (voice.audio != nullptr) {
            voice.fade_length = length;
        }
    }
}

void AudioPlayer::feed_ahead(std::size_t frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME
{
    engine::feed_ahead(playing_, frames, pace);
    for (Voice& voice : fading_) {
        engine::feed_ahead(voice, frames, pace);
    }
}

std::size_t AudioPlayer::steps_left(std::span<Stretcher*> into) const noexcept EVENFLOW_REALTIME
{
    std::size_t count = 0;
    const auto add = [&](const Voice& voice) noexcept EVENFLOW_REALTIME {
        if (voice.stretcher != nullptr && voice.stretcher->step_left() && count < into.size()) {
            into[count++] = voice.stretcher;
        }
    };
    add(playing_);
    for (const Voice& voice : fading_) {
        add(voice);
    }
    for (const Prepared& prepared : prepared_) {
        add(prepared.voice);
    }
    return count;
}

double AudioPlayer::place() const noexcept EVENFLOW_REALTIME
{
    return playing_.plan != nullptr ? stretched_tick(playing_)
                                    : static_cast<double>(playing_.position);
}

double AudioPlayer::progress(const AudioClipNode& clip) const noexcept EVENFLOW_REALTIME
{
    double at = static_cast<double>(playing_.position);
    double start = static_cast<double>(clip.settings.start);
    double end = static_cast<double>(clip.settings.end);
    if (const StretchPlan* const plan = playing_.plan) {
        at = stretched_tick(playing_);
        start = plan->start_tick;
        end = plan->loop ? plan->loop_end_tick : plan->end_tick;
    }
    return end > start ? std::clamp((at - start) / (end - start), 0.0, 1.0) : 1.0;
}

} // namespace evenflow::engine
