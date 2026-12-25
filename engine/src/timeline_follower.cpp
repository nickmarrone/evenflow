// SPDX-License-Identifier: AGPL-3.0-or-later

#include "timeline_follower.hpp"

#include <algorithm>
#include <cmath>
#include <variant>

namespace evenflow::engine {
namespace {

// The audio of a run that is not stretched, else null.
const AudioClipNode* by_frames(const TimelineRun& run) noexcept EVENFLOW_REALTIME
{
    const auto* const audio = std::get_if<AudioClipNode>(&run.clip.content);
    return audio != nullptr && audio->settings.stretch == nullptr ? audio : nullptr;
}

const AudioClipNode* audio_at(const TimelineRuns& runs, Tick at) noexcept EVENFLOW_REALTIME
{
    const TimelineRun* const run = runs.at(at);
    return run != nullptr ? std::get_if<AudioClipNode>(&run->clip.content) : nullptr;
}

std::int64_t length_in_frames(const AudioClipNode& audio) noexcept EVENFLOW_REALTIME
{
    const std::size_t end = std::min(audio.settings.end, audio.audio->frames());
    return static_cast<std::int64_t>(end - std::min(end, audio.settings.start));
}

double inside_loop(double place, bool loop, double begin, double end) noexcept EVENFLOW_REALTIME
{
    return loop && end > begin && place >= end ? begin + std::fmod(place - begin, end - begin)
                                               : place;
}

// How far in `run` is at `at`, which `tick` is the first tick to sound from: as many frames
// as if it had played from its start at this tempo.
Into into_run(const TimelineRun& run, const TickPosition& at, Tick tick,
              const SongRate& rate) noexcept EVENFLOW_REALTIME
{
    const std::int64_t since = rate.samples_since(run.start, at);
    if (by_frames(run) != nullptr) {
        return {.frames = static_cast<std::size_t>(since), .resumes = true};
    }
    if (std::holds_alternative<MidiClipNode>(run.clip.content)) {
        return {.ticks = static_cast<double>(tick - run.start), .resumes = true};
    }
    return {.ticks = rate.ticks_since(run.start, at), .resumes = true};
}

// How long before a clip starts it is got ready, as TrackLaunches has it.
constexpr std::int64_t preparation_frames = 24'000;

} // namespace

void TimelineFollower::start(const TimelineRun& run, std::size_t frame, Tick tick,
                             const Into& into, const SongRate& rate, std::size_t since,
                             ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    TakeOver over;
    if (run.crossfade > 0) {
        over = {.frames = static_cast<std::size_t>(
                    rate.samples_until({.tick = run.start}, run.start + run.crossfade)),
                .done = since,
                .equal_power = run.shape == Crossfade::Shape::equal_power};
    }
    sound.change({.frame = static_cast<std::uint32_t>(frame),
                  .starts = true,
                  .tick = tick,
                  .clip = run.clip.id,
                  .into = into,
                  .over = over});
    plays_ = true;
    clip_ = run.clip.id;
    ends_at_ = run.end;
    if (const AudioClipNode* const audio = by_frames(run)) {
        frames_left_ = static_cast<std::int64_t>(frame) + length_in_frames(*audio)
                       - static_cast<std::int64_t>(into.frames);
        start_ = run.start;
        first_frame_ = audio->settings.start;
    }
}

void TimelineFollower::stop(std::size_t frame, Tick tick, ClipPlayer& sound) noexcept
    EVENFLOW_REALTIME
{
    sound.change({.frame = static_cast<std::uint32_t>(frame), .tick = tick});
    plays_ = false;
}

bool TimelineFollower::is_right(const TimelineRun& run, const Into& into, const SongRate& rate,
                                const ClipPlayer& sound) const noexcept EVENFLOW_REALTIME
{
    if (!plays_ || sound.playing() != run.clip.id || clip_ != run.clip.id) {
        return false;
    }
    if (const AudioClipNode* const audio = by_frames(run)) {
        // It plays at its own speed whatever the tempo has been, so what counts is whether
        // it has been moved, or has been trimmed so that it goes on as it was.
        const auto later = static_cast<std::int64_t>(audio->settings.start)
                           - static_cast<std::int64_t>(first_frame_);
        const std::int64_t moved = run.start >= start_
                                       ? rate.samples_until({.tick = start_}, run.start)
                                       : -rate.samples_until({.tick = run.start}, start_);
        return std::abs(later - moved) <= 1;
    }
    if (const auto* const notes = std::get_if<MidiClipNode>(&run.clip.content)) {
        const auto fold = [&](double at) noexcept EVENFLOW_REALTIME {
            return inside_loop(at, notes->loop, static_cast<double>(notes->loop_begin),
                               static_cast<double>(notes->loop_end));
        };
        return fold(static_cast<double>(notes->start) + into.ticks) == fold(sound.place());
    }
    const StretchPlan& plan = *std::get<AudioClipNode>(run.clip.content).settings.stretch;
    const auto fold = [&](double at) noexcept EVENFLOW_REALTIME {
        return inside_loop(at, plan.loop, plan.loop_start_tick, plan.loop_end_tick);
    };
    // It began up to a sample after its tick, and was placed there as if on it.
    const double close = 2.0 * rate.at(run.start).ticks_per_sample() + 1.0;
    const double apart = std::abs(fold(plan.start_tick + into.ticks) - fold(sound.place()));
    return apart <= close
           || (plan.loop && plan.loop_end_tick - plan.loop_start_tick - apart <= close);
}

void TimelineFollower::look_up(const TransportBlock& block, Tick now, std::size_t frame,
                               const TimelineRuns& runs, ClipPlayer& sound) noexcept
    EVENFLOW_REALTIME
{
    const std::size_t next = runs.first_from(now);
    const TimelineRun* const run = next > 0 ? &runs.all()[next - 1] : nullptr;
    if (run != nullptr && now < run->end) {
        const Into into =
            into_run(*run, block.along().advance(block.start(), static_cast<std::int64_t>(frame)),
                     now, block.along());
        const AudioClipNode* const audio = by_frames(*run);
        if (!block.starts() && is_right(*run, into, block.along(), sound)) {
            ends_at_ = run->end;
            sound.set_since(into.ticks);
            if (audio != nullptr) {
                frames_left_ = sound.frames_left();
                start_ = run->start;
                first_frame_ = audio->settings.start;
            }
            return;
        }
        if (audio == nullptr
            || static_cast<std::int64_t>(into.frames) < length_in_frames(*audio)) {
            const TickPosition at =
                block.along().advance(block.start(), static_cast<std::int64_t>(frame));
            // In the middle of a crossfade the one before is heard too.
            if (now < run->start + run->crossfade && next > 1 && sound.has_room(2)) {
                const TimelineRun& before = runs.all()[next - 2];
                const Into there = into_run(before, at, now, block.along());
                const AudioClipNode* const frames = by_frames(before);
                if ((block.starts() || !is_right(before, there, block.along(), sound))
                    && (frames == nullptr
                        || static_cast<std::int64_t>(there.frames) < length_in_frames(*frames))) {
                    start(before, frame, now, there, block.along(), 0, sound);
                }
            }
            start(*run, frame, now, into, block.along(),
                  static_cast<std::size_t>(block.along().samples_since(run->start, at)), sound);
            return;
        }
    }
    if (sound.playing()) {
        stop(frame, now, sound);
    }
    plays_ = false;
}

void TimelineFollower::begin_block(const TransportBlock& block, const TimelineRuns& runs,
                                   ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    if (!block.playing()) {
        if (sound.playing()) {
            stop(0, block.first_tick(), sound);
        }
        plays_ = false;
        looks_again_ = true;
        return;
    }
    if (looks_again_ || block.starts() || block.halts()) {
        looks_again_ = false;
        look_up(block, block.first_tick(), block.lead_in(), runs, sound);
    }
    go_on(block, block.first_tick(), runs, sound);
}

void TimelineFollower::join(const TransportBlock& block, Tick tick, std::size_t frame,
                            const TimelineRuns& runs, ClipPlayer& sound) noexcept
    EVENFLOW_REALTIME
{
    // What plays now is the Grid's.
    stop(frame, tick, sound);
    looks_again_ = false;
    look_up(block, tick, frame, runs, sound);
    go_on(block, tick, runs, sound);
}

void TimelineFollower::go_on(const TransportBlock& block, Tick from, const TimelineRuns& runs,
                             ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    std::size_t next = runs.first_from(from);
    constexpr auto never = static_cast<std::size_t>(-1);
    while (true) {
        const TimelineRun* const run =
            next < runs.all().size() && runs.all()[next].start < block.end_tick()
                ? &runs.all()[next]
                : nullptr;
        const std::size_t starts = run != nullptr ? block.sample_offset(run->start) : never;
        std::size_t ends = never;
        Tick end = 0;
        if (plays_ && ends_at_ != TimelineRun::by_itself) {
            if (ends_at_ < block.end_tick()) {
                end = std::max(ends_at_, block.first_tick());
                ends = block.sample_offset(end);
            }
        } else if (plays_ && frames_left_ < block.frames()) {
            ends = static_cast<std::size_t>(std::max<std::int64_t>(frames_left_, 0));
            end = std::clamp(block.along().advance(block.start(), static_cast<std::int64_t>(ends)).tick,
                             block.first_tick(), block.end_tick());
        }
        if (starts == never && ends == never) {
            break;
        }
        if (!sound.has_room()) {
            looks_again_ = true; // the rest is late
            break;
        }
        if (starts <= ends) {
            start(*run, starts, run->start, {}, block.along(), 0, sound); // in place of the one before
            ++next;
        } else {
            stop(ends, end, sound);
        }
    }
    frames_left_ -= block.frames();
}

bool TimelineFollower::plays_from_disk(const TimelineRuns& runs, Tick at) noexcept
    EVENFLOW_REALTIME
{
    const AudioClipNode* const audio = audio_at(runs, at);
    return audio != nullptr && audio->audio != nullptr && audio->audio->disk() != nullptr;
}

bool TimelineFollower::takes_time(const TimelineRuns& runs, Tick at) noexcept EVENFLOW_REALTIME
{
    const AudioClipNode* const audio = audio_at(runs, at);
    return audio != nullptr && audio->plan != nullptr && audio->plan->stretchers != nullptr;
}

void TimelineFollower::look_to(const TickPosition& at, const SongRate& rate,
                        const std::optional<LoopRange>& loop, std::size_t lead,
                               const TimelineRuns& runs, ClipPlayer& sound) noexcept
    EVENFLOW_REALTIME
{
    const Tick tick = at.tick + (at.fraction > 0 ? 1 : 0);
    std::optional<ClipPlayer::Ahead> ahead;
    if (takes_time(runs, tick) || plays_from_disk(runs, tick)) {
        const TimelineRun& run = *runs.at(tick);
        ahead = {.clip = run.clip.id,
                 .lead = lead,
                 .pace = Pace(rate.at(at.tick), rate.song(), at, loop),
                 .into = into_run(run, at, tick, rate)};
    }
    sound.get_ready(ahead, ClipPlayer::jump_place);
}

void TimelineFollower::ask_ahead(const TransportBlock& block, const TimelineRuns& runs) noexcept
    EVENFLOW_REALTIME
{
    constexpr double seconds = 2.0;
    const SongRate rate = block.along();
    const auto frames = static_cast<std::int64_t>(seconds * rate.sample_rate());
    const auto& loop = block.loop();
    const auto ask = [&](const TimelineRun& run, const TickPosition& at, const Into& into) noexcept
                         EVENFLOW_REALTIME {
        if (const auto* const audio = std::get_if<AudioClipNode>(&run.clip.content)) {
            want_first(*audio, into, static_cast<std::size_t>(frames),
                       Pace(rate.at(at.tick), rate.song(), at, loop));
        }
    };
    // Once for all of them: along a ramp of the tempo this takes some looking.
    const Tick far = rate.advance(block.start(), frames).tick;
    const auto look = [&](Tick from, Tick until) noexcept EVENFLOW_REALTIME {
        for (std::size_t n = runs.first_from(from); n < runs.all().size(); ++n) {
            const TimelineRun& run = runs.all()[n];
            if (run.start > until) {
                return;
            }
            ask(run, {.tick = run.start}, {});
        }
    };
    look(block.end_tick(), loop ? std::min(loop->end - 1, far) : far);
    if (!loop || loop->end > far) {
        return;
    }
    const TickPosition back{.tick = loop->start};
    if (const TimelineRun* const run = runs.at(loop->start); run != nullptr) {
        ask(*run, back, into_run(*run, back, loop->start, rate));
    }
    look(loop->start + 1, std::min(loop->end - 1, far - (loop->end - loop->start)));
}

void TimelineFollower::look_ahead(const TransportBlock& block, const TimelineRuns& runs,
                                  ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    if (block.playing() && runs.any_from_disk()) {
        ask_ahead(block, runs);
    }
    std::optional<ClipPlayer::Ahead> ahead;
    const auto& loop = block.loop();
    std::size_t next = runs.first_from(block.end_tick());
    Tick before = 0; // of the loop range, when it is after its return
    if (loop && (next == runs.all().size() || runs.all()[next].start >= loop->end)) {
        // What is at its start is got ready in another place.
        next = runs.first_from(loop->start + 1);
        before = loop->end - loop->start;
    }
    if (block.playing() && next < runs.all().size()
        && (before == 0 || runs.all()[next].start < loop->end)) {
        const TimelineRun& run = runs.all()[next];
        const std::int64_t left = std::max<std::int64_t>(
            block.along().samples_until(block.start(), run.start + before,
                                        preparation_frames + block.frames())
                - block.frames(),
            0);
        if (left < preparation_frames) {
            ahead = ClipPlayer::Ahead{.clip = run.clip.id, .lead = static_cast<std::size_t>(left)};
        }
    }
    sound.get_ready(ahead, ClipPlayer::timeline_place);
}

} // namespace evenflow::engine
