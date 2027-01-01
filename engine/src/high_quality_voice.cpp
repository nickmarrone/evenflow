// SPDX-License-Identifier: AGPL-3.0-or-later

#include "high_quality_voice.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

namespace evenflow::engine {
namespace {

// The ratios the stretcher is ever set to, output frames per input frame.
constexpr double min_ratio = 1.0 / 8.0;
constexpr double max_ratio = 8.0;
// What the stretcher is fed is heard a little later, so after a change of
// tempo the sound is off by what was already on its way. The voice measures
// that and takes it up over this many frames, never changing the speed by
// more than max_correction to do so. A difference up to the dead zone (a third
// of a millisecond) is left, for a steady speed; but one that is being taken up is so to the
// last frame, so that nothing is left of a change of tempo (TMP-5).
constexpr double correction_frames = 2'400.0;
constexpr double max_correction = 0.3;
constexpr double dead_zone_frames = 16.0;
constexpr double taken_up_frames = 1.0;
// The most pushes one render may make (a guard: a working stretcher needs a
// handful per block, and a few more to fill up at the start).
constexpr int max_pushes = 1024;
// A stretcher that rested takes over after so many frames, in which the clip plays its source
// at the tempo's speed, and so off its pitch. Its steps are spread over them, which is no more
// of them than it takes when it plays: many tracks wake at once.
constexpr std::size_t wakes_over = 7'200;
constexpr std::size_t between_steps = 600;
// Played directly for so long, it rests: not where a ramp only passes through its tempo.
constexpr std::size_t rests_after = 48'000;

double wrap_into_loop(const StretchPlan& plan, double tick) noexcept EVENFLOW_REALTIME
{
    if (plan.loop && tick >= plan.loop_end_tick) {
        return plan.loop_start_tick
               + std::fmod(tick - plan.loop_start_tick, plan.loop_end_tick - plan.loop_start_tick);
    }
    return tick;
}

double source_frame(const StretchPlan& plan, double tick) noexcept EVENFLOW_REALTIME
{
    std::size_t hint = 0;
    return plan.map.frame_at(tick, hint);
}

std::int64_t whole_frame(double frame) noexcept EVENFLOW_REALTIME
{
    return static_cast<std::int64_t>(std::llround(frame));
}

// The ratio that plays the audio at the voice's feeding position at the
// Transport's speed; the last one while the Transport stands still.
double nominal_ratio(Voice& voice, double ticks_per_frame, double frames_per_tick) noexcept
    EVENFLOW_REALTIME
{
    if (!(ticks_per_frame > 0.0) || !(frames_per_tick > 0.0)) {
        return voice.ratio > 0.0 ? voice.ratio : 1.0;
    }
    return std::clamp(1.0 / (ticks_per_frame * frames_per_tick), min_ratio, max_ratio);
}

// The loop that a voice is fed, in frames of its audio.
struct FeedLoop {
    std::int64_t start = 0;
    std::int64_t end = 0;
};

// Copies frames [first, first + count) of the voice's audio into the
// stretcher's input; frames before 0 or from `limit` on are silent. In a `loop` what comes
// after its end is its start.
// Of a sound played from the disk what is not there is silent too, and fades out and in.
void fill_input(Voice& voice, Stretcher& stretcher, std::int64_t first, std::size_t count,
                std::int64_t limit, const std::optional<FeedLoop>& loop = {}) noexcept
    EVENFLOW_REALTIME
{
    const AudioData& audio = *voice.audio;
    const auto place = [&](std::int64_t frame) noexcept EVENFLOW_REALTIME {
        // The limit is before the audio where silence leads in to its start.
        return static_cast<std::size_t>(std::max<std::int64_t>(
            std::min({frame, limit, static_cast<std::int64_t>(audio.frames())}), 0));
    };
    const auto length = static_cast<std::int64_t>(count);
    const DiskSound* const sound = audio.disk();
    const FrameSpan now{.first = place(first), .end = place(first + length)};
    // With what comes after, as much again, to know whether to fade out.
    const std::int64_t after = first + 2 * length;
    FrameSpans next{FrameSpan{.first = now.first, .end = place(after)}, {}};
    if (loop && after > loop->end) {
        next = {FrameSpan{.first = now.first, .end = place(loop->end)},
                FrameSpan{.first = place(loop->start),
                          .end = place(std::min(loop->start + after - loop->end, loop->end))}};
    }
    if (sound != nullptr) {
        for (const FrameSpan& span : next) {
            sound->want(span.first, span.end, true);
        }
    }
    const HeldSpans held(sound, {now, {}}, voice.waits);
    if (!held) {
        std::fill_n(stretcher.in_left.data(), count, 0.0F);
        std::fill_n(stretcher.in_right.data(), count, 0.0F);
        voice.feeds_nothing = true;
        return;
    }
    const float* source_left = audio.channel(0).data();
    const float* source_right = audio.channel(audio.channel_count() - 1).data();
    const std::int64_t end = std::min(limit, static_cast<std::int64_t>(audio.frames()));
    for (std::size_t n = 0; n < count; ++n) {
        const std::int64_t frame = first + static_cast<std::int64_t>(n);
        const bool inside = frame >= 0 && frame < end;
        stretcher.in_left[n] = inside ? source_left[frame] : 0.0f;
        stretcher.in_right[n] = inside ? source_right[frame] : 0.0f;
    }
    const bool ends = sound != nullptr && !HeldSpans(sound, next, voice.waits);
    if (ends || voice.feeds_nothing) {
        for (std::size_t n = 0; n < count; ++n) {
            const float in = static_cast<float>(n + 1) / static_cast<float>(count);
            const float by = (voice.feeds_nothing ? in : 1.0F) * (ends ? 1.0F - in : 1.0F);
            stretcher.in_left[n] *= by;
            stretcher.in_right[n] *= by;
        }
    }
    voice.feeds_nothing = ends;
}

// What fill_next() put into the stretcher's input.
struct NextInput {
    std::size_t frames = 0;
    bool whole_window = false; // it completes the window, so pushing it takes a step
};

// Puts what the stretcher, which has no output ready, needs next into its input, up to
// the loop's end, and sets the ratio that keeps its output on the voice's tick. It
// is for the caller to push.
NextInput fill_next(Voice& voice, const Pace& pace) noexcept EVENFLOW_REALTIME
{
    const StretchPlan& plan = *voice.plan;
    Stretcher& stretcher = *voice.stretcher;
    StretchEngine& engine = *stretcher.engine;

    const std::size_t wanted = std::max<std::size_t>(engine.wanted(), 1);
    std::size_t count = std::min(wanted, StretchEngine::max_push);
    std::int64_t loop_end = 0;
    if (plan.loop) {
        loop_end = whole_frame(source_frame(plan, plan.loop_end_tick));
        if (voice.feed_frame < loop_end) {
            count = std::min(count, static_cast<std::size_t>(loop_end - voice.feed_frame));
        }
    }

    // The middle of the window the stretcher takes next: where it is in the
    // clip (in passes of the loop, as feed_tick), and so the speed there.
    const double middle = static_cast<double>(engine.start_pad()) - static_cast<double>(wanted);
    const double feed_speed =
        plan.map.frames_per_tick_at(voice.feed_tick - voice.feed_offset, voice.anchor_hint);
    const double middle_tick =
        feed_speed > 0.0 ? voice.feed_tick - middle / feed_speed : voice.feed_tick;
    double in_clip = middle_tick - voice.feed_offset;
    if (voice.feed_offset > 0.0 && in_clip < plan.loop_start_tick) {
        in_clip += plan.loop_end_tick - plan.loop_start_tick; // still in the pass before
    }
    // When that is heard: after the output put aside, and what is in the stretcher.
    const double ahead =
        static_cast<double>(engine.start_delay()) - static_cast<double>(voice.trim);
    const std::size_t aside = stretcher.output_aside() + voice.wakes_in;
    const Pace::Then heard = pace.changes()
                                 ? pace.after(static_cast<double>(aside) + std::max(ahead, 0.0))
                                 : Pace::Then{.speed = pace.now()};
    double ratio = nominal_ratio(voice, heard.speed,
                                 plan.map.frames_per_tick_at(in_clip, voice.anchor_hint));
    if (heard.speed > 0.0) {
        // The tick that the voice will be at then. One that is yet to sound has no speed of
        // its own, but what it has put aside will be heard at the Transport's.
        const double aside_speed = voice.rate != 0.0 ? voice.rate : pace.now();
        const double tick = voice.tick + static_cast<double>(voice.elapsed) * voice.rate
                            + (pace.changes() ? heard.ticks
                                              : static_cast<double>(aside) * aside_speed
                                                    + ahead * pace.now());
        const double late = (tick - middle_tick) / heard.speed;
        voice.takes_up = std::abs(late) > (voice.takes_up ? taken_up_frames : dead_zone_frames);
        if (voice.takes_up) {
            ratio *= 1.0 - std::clamp(late / correction_frames, -max_correction, max_correction);
            ratio = std::clamp(ratio, min_ratio, max_ratio);
        }
    }
    if (ratio != voice.ratio) {
        engine.set_ratio(ratio);
        voice.ratio = ratio;
    }

    // Without a loop the audio ends at the end marker.
    const std::int64_t limit = plan.loop ? std::numeric_limits<std::int64_t>::max()
                                         : whole_frame(source_frame(plan, plan.end_tick));
    std::optional<FeedLoop> loop;
    if (plan.loop) {
        loop = {.start = whole_frame(source_frame(plan, plan.loop_start_tick)), .end = loop_end};
    }
    fill_input(voice, stretcher, voice.feed_frame, count, limit, loop);
    voice.feed_frame += static_cast<std::int64_t>(count);
    if (plan.loop && voice.feed_frame >= loop_end) {
        voice.feed_frame = whole_frame(source_frame(plan, plan.loop_start_tick));
        voice.feed_offset += plan.loop_end_tick - plan.loop_start_tick;
    }
    voice.feed_tick = plan.map.tick_at(static_cast<double>(voice.feed_frame)) + voice.feed_offset;
    return {.frames = count, .whole_window = count == wanted};
}

// Feeds the stretcher, which has no output ready.
void feed(Voice& voice, const Pace& pace) noexcept EVENFLOW_REALTIME
{
    Stretcher& stretcher = *voice.stretcher;
    const NextInput next = fill_next(voice, pace);
    stretcher.engine->push(stretcher.in_left.data(), stretcher.in_right.data(), next.frames);
}

// Feeds the stretcher, which has no output ready, up to the push that completes
// its next window, and leaves that one (Stretcher::leave_step()).
void leave_next_step(Voice& voice, const Pace& pace) noexcept EVENFLOW_REALTIME
{
    Stretcher& stretcher = *voice.stretcher;
    for (int pushes = 0; pushes < max_pushes; ++pushes) {
        const NextInput next = fill_next(voice, pace);
        if (next.whole_window) {
            stretcher.leave_step(next.frames);
            return;
        }
        stretcher.engine->push(stretcher.in_left.data(), stretcher.in_right.data(), next.frames);
    }
}

// Fills the stretcher with what comes before tick `from`, where the voice is or will be
// once it is heard, and sets it to drop its start delay: done when the Transport's
// speed is known, before the voice's first render or in it.
void prime(Voice& voice, double from, double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    const StretchPlan& plan = *voice.plan;
    Stretcher& stretcher = *voice.stretcher;
    StretchEngine& engine = *stretcher.engine;
    stretcher.drop_step();
    engine.reset();

    const double in_clip = wrap_into_loop(plan, from);
    voice.feed_frame = whole_frame(source_frame(plan, in_clip));
    voice.feed_offset = from - in_clip;
    voice.feed_tick = from;
    voice.ratio = nominal_ratio(
        voice, ticks_per_frame, plan.map.frames_per_tick_at(in_clip, voice.anchor_hint));
    engine.set_ratio(voice.ratio);

    voice.trim = engine.start_delay();
    std::size_t pad = engine.start_pad();
    std::int64_t first = voice.feed_frame - static_cast<std::int64_t>(pad);
    while (pad > 0) {
        const std::size_t count = std::min(pad, StretchEngine::max_push);
        // Silence is the audio from `first` on cut off at `first`.
        fill_input(voice, stretcher, first, count,
                   voice.lead_with_audio ? voice.feed_frame : first);
        engine.push(stretcher.in_left.data(), stretcher.in_right.data(), count);
        first += static_cast<std::int64_t>(count);
        pad -= count;
    }
}

// Drops what the stretcher has ready of its start delay: what it gives before
// the voice's tick.
void drop_start_delay(Voice& voice) noexcept EVENFLOW_REALTIME
{
    voice.trim -= voice.stretcher->take_output(voice.trim).frames;
}

// Whether `voice`, at `tick`, plays its source directly.
bool is_direct(const Voice& voice, double tick, double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    std::size_t hint = voice.anchor_hint;
    return plays_directly(*voice.plan, ticks_per_frame,
                          voice.plan->map.own_frames_per_tick_at(tick, hint));
}

void rest(Voice& voice) noexcept EVENFLOW_REALTIME
{
    voice.stretcher->drop_step();
    voice.ratio = 0.0;
    voice.trim = 0;
    voice.takes_up = false;
    voice.rest = Voice::Rest::rests;
}

// Gets the stretcher of `voice`, which rests, ready for where the voice will be.
void wake(Voice& voice, const Pace& pace) noexcept EVENFLOW_REALTIME
{
    const auto over = static_cast<double>(wakes_over);
    const Pace::Then then =
        pace.changes() ? pace.after(over) : Pace::Then{.ticks = over * pace.now(), .speed = pace.now()};
    voice.rest = Voice::Rest::wakes;
    voice.wakes_in = wakes_over;
    voice.leaves_direct = true;
    voice.direct_for = 0;
    voice.lead_with_audio = true;
    prime(voice, voice.tick + static_cast<double>(voice.elapsed) * voice.rate + then.ticks, then.speed);
}

// After a block of `frames` frames: goes on with that, a step at a time. Each clip has
// moments of its own for them. What is left at the end is done then.
void go_on_waking(Voice& voice, std::size_t frames, const Pace& pace) noexcept EVENFLOW_REALTIME
{
    const std::size_t moment = static_cast<std::size_t>(voice.clip) * 211 % between_steps;
    const std::size_t at = wakes_over - voice.wakes_in + moment;
    if (at / between_steps == (at - std::min(at, frames)) / between_steps) {
        return;
    }
    while (voice.trim > 0 && voice.stretcher->output_ready() > 0) {
        drop_start_delay(voice);
    }
    if (voice.trim > 0) {
        leave_next_step(voice, pace);
    }
}

// Renders `voice` while its stretcher rests or wakes: from its source, at the Transport's
// speed. Returns for how many of `count` frames that was, and whether the clip ended.
struct Rested {
    std::size_t frames = 0;
    bool finished = false;
};
Rested render_rested(Voice& voice, double* left, double* right, std::size_t count,
                     const Pace& pace) noexcept EVENFLOW_REALTIME
{
    const StretchPlan& plan = *voice.plan;
    const AudioData& audio = *voice.audio;
    const float* source_left = audio.channel(0).data();
    const float* source_right = audio.channel(audio.channel_count() - 1).data();
    const auto size = voice.reads_nothing ? 0 : static_cast<std::ptrdiff_t>(audio.frames());
    std::size_t hint = 0;
    for (std::size_t n = 0; n < count; ++n, ++voice.elapsed) {
        if (voice.rest == Voice::Rest::wakes && voice.wakes_in == 0) {
            voice.rest = Voice::Rest::none;
            return {.frames = n};
        }
        const double tick = voice.tick + static_cast<double>(voice.elapsed) * voice.rate;
        if (!plan.loop && tick >= plan.end_tick) {
            return {.frames = n, .finished = true};
        }
        const double in_clip = wrap_into_loop(plan, tick);
        if (voice.rest == Voice::Rest::rests && voice.rate > 0.0
            && !plays_directly(plan, voice.rate, plan.map.own_frames_per_tick_at(in_clip, hint))) {
            wake(voice, pace.further(n));
        }
        const double gain = voice.next_gain(voice.rate);
        double read = plan.map.own_frame_at(in_clip, hint) - voice.direct_phase;
        if (voice.rest == Voice::Rest::rests) {
            read = std::round(read);
        } else {
            --voice.wakes_in;
        }
        read = read_round(plan, size, read);
        left[n] += gain * interpolate(source_left, size, read);
        right[n] += gain * interpolate(source_right, size, read);
    }
    return {.frames = count};
}

} // namespace

double stretched_tick(const Voice& voice) noexcept EVENFLOW_REALTIME
{
    return wrap_into_loop(*voice.plan, voice.tick + static_cast<double>(voice.elapsed) * voice.rate);
}

void start_high_quality(Voice& voice, Stretcher& stretcher, double tick,
                        bool lead_with_audio) noexcept EVENFLOW_REALTIME
{
    voice.stretcher = &stretcher;
    voice.tick = wrap_into_loop(*voice.plan, tick);
    voice.elapsed = 0;
    voice.rate = 0.0;
    voice.ratio = 0.0; // not primed yet
    voice.takes_up = false;
    voice.sounded = false;
    voice.lead_with_audio = lead_with_audio;
}

void feed_ahead(Voice& voice, std::size_t frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME
{
    if (voice.stretcher == nullptr || voice.ratio == 0.0) {
        return;
    }
    if (voice.rest == Voice::Rest::wakes) {
        go_on_waking(voice, frames, pace);
        return;
    }
    const StretchPlan& plan = *voice.plan;
    Stretcher& stretcher = *voice.stretcher;
    if (stretcher.step_due() || stretcher.output_aside() != 0) {
        return; // it has one already
    }
    const std::size_t ready = stretcher.output_ready();
    if (ready >= frames || ready > StretchEngine::max_push) {
        return;
    }
    // Nor for a voice that is over before it would be heard.
    const double tick = voice.tick + static_cast<double>(voice.elapsed + ready) * voice.rate;
    if ((voice.fade_length != 0 && voice.fade_left <= ready)
        || (!plan.loop && tick >= plan.end_tick)) {
        return;
    }
    stretcher.put_output_aside();
    leave_next_step(voice, pace);
}

bool prepare_high_quality(Voice& voice, std::size_t frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME
{
    if (voice.ratio == 0.0) {
        if (voice.plan->rests && is_direct(voice, voice.tick, pace.now())) {
            return true; // it is not needed
        }
        prime(voice, voice.tick, pace.now());
        return false;
    }
    while (voice.trim > 0 && voice.stretcher->output_ready() > 0) {
        drop_start_delay(voice);
    }
    if (voice.trim > 0) {
        leave_next_step(voice, pace);
        return false;
    }
    feed_ahead(voice, frames, pace);
    return true;
}

void clear_voice(Voice& voice) noexcept EVENFLOW_REALTIME
{
    StretcherPool::give_back(voice.stretcher);
    voice = Voice{};
}

void render_high_quality(Voice& voice, double* left, double* right, std::size_t frames,
                         std::size_t fade_frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME
{
    const StretchPlan& plan = *voice.plan;
    Stretcher& stretcher = *voice.stretcher;
    const AudioData& audio = *voice.audio;
    const float* source_left = audio.channel(0).data();
    const float* source_right = audio.channel(audio.channel_count() - 1).data();
    const auto size = voice.reads_nothing ? 0 : static_cast<std::ptrdiff_t>(audio.frames());
    std::size_t hint = 0; // the Anchors' segment at the frame heard
    const double ticks_per_frame = pace.now();
    if (!voice.sounded && voice.ratio == 0.0 && plan.rests
        && is_direct(voice, voice.tick, ticks_per_frame)) {
        voice.rest = Voice::Rest::rests;
    }
    if (voice.ratio == 0.0 && voice.rest == Voice::Rest::none) {
        prime(voice, voice.tick, ticks_per_frame);
    }
    if (!voice.sounded) {
        voice.sounded = true;
        // At its own speed, it plays the file from its first frame.
        voice.start_direct(plays_directly(plan, ticks_per_frame,
                                          plan.map.own_frames_per_tick_at(voice.tick, hint)),
                           plan.map.own_frame_at(voice.tick, hint), fade_frames);
    }
    // As in render_stretched(): the voice is at tick + elapsed * rate, a new
    // base whenever the Transport's speed changes.
    if (voice.rate != ticks_per_frame) {
        voice.tick += static_cast<double>(voice.elapsed) * voice.rate;
        voice.elapsed = 0;
        voice.rate = ticks_per_frame;
    }
    const std::size_t count = voice.fade_length != 0 ? std::min(frames, voice.fade_left) : frames;

    std::size_t n = 0;
    bool finished = false;
    if (voice.rest != Voice::Rest::none) {
        const Rested rested = render_rested(voice, left, right, count, pace);
        n = rested.frames;
        finished = rested.finished;
    }
    int pushes = 0;
    while (n < count && !finished) {
        if (stretcher.output_ready() == 0) {
            if (pushes++ == max_pushes) {
                break; // never with a working stretcher; silence rather than a hang
            }
            feed(voice, pace.further(n));
            continue;
        }
        if (voice.trim > 0) {
            drop_start_delay(voice);
            continue;
        }
        const Stretcher::Output got = stretcher.take_output(count - n);
        for (std::size_t i = got.first; i < got.first + got.frames; ++i, ++n, ++voice.elapsed) {
            const double tick = voice.tick + static_cast<double>(voice.elapsed) * voice.rate;
            if (!plan.loop && tick >= plan.end_tick) {
                finished = true;
                break;
            }
            const double gain = voice.next_gain(voice.rate);
            double sample_left = static_cast<double>(stretcher.out_left[i]);
            double sample_right = static_cast<double>(stretcher.out_right[i]);
            const double in_clip = wrap_into_loop(plan, tick);
            double read = 0.0;
            const bool own_speed =
                plays_directly(plan, voice.rate, plan.map.own_frames_per_tick_at(in_clip, hint));
            const double direct =
                voice.follow_speed(own_speed && !voice.leaves_direct,
                                   plan.map.own_frame_at(in_clip, hint), fade_frames, read);
            voice.leaves_direct = voice.leaves_direct && direct != 0.0;
            voice.direct_for = own_speed && direct == 1.0 ? voice.direct_for + 1 : 0;
            if (direct != 0.0) {
                read = read_round(plan, size, read);
                const double direct_left = interpolate(source_left, size, read);
                const double direct_right = interpolate(source_right, size, read);
                if (direct == 1.0) {
                    sample_left = direct_left;
                    sample_right = direct_right;
                } else {
                    sample_left = (1.0 - direct) * sample_left + direct * direct_left;
                    sample_right = (1.0 - direct) * sample_right + direct * direct_right;
                }
            }
            left[n] += gain * sample_left;
            right[n] += gain * sample_right;
        }
    }
    const double frame = source_frame(plan, stretched_tick(voice));
    voice.position = frame > 0.0 ? static_cast<std::size_t>(frame) : 0;

    const bool at_end = !plan.loop
                        && voice.tick + static_cast<double>(voice.elapsed) * voice.rate
                               >= plan.end_tick;
    if (finished || at_end || (voice.fade_length != 0 && voice.fade_left == 0)) {
        clear_voice(voice);
    } else if (plan.rests && voice.rest == Voice::Rest::none && voice.direct_for >= rests_after) {
        rest(voice);
    }
}

} // namespace evenflow::engine
