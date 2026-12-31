// SPDX-License-Identifier: AGPL-3.0-or-later

#include "track_launches.hpp"

#include <evenflow/engine/launch_quantization.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {
namespace {

// How long before a launch its clip is got ready: half a second at 48 kHz, many
// times what that takes, and short enough that the tempo it is got ready for is
// most likely the one it starts at.
constexpr std::int64_t preparation_frames = 24'000;

// `into` after the start marker, where the clip can be: before it a loop is as if it had come
// round, and a clip without one is at its start.
double inside(double into, bool loop, double loop_length) noexcept EVENFLOW_REALTIME
{
    if (into >= 0.0) {
        return into;
    }
    return loop && loop_length > 0.0 ? into + std::ceil(-into / loop_length) * loop_length : 0.0;
}

double inside(double into, const MidiClipNode& clip) noexcept EVENFLOW_REALTIME
{
    return inside(into, clip.loop, static_cast<double>(clip.segment_end() - clip.loop_begin));
}

double inside(double into, const StretchPlan& plan) noexcept EVENFLOW_REALTIME
{
    return inside(into, plan.loop, plan.loop_end_tick - plan.loop_start_tick);
}

bool plays_by_frames(const ClipNode& clip) noexcept EVENFLOW_REALTIME
{
    const auto* const audio = std::get_if<AudioClipNode>(&clip.content);
    return audio != nullptr && audio->settings.stretch == nullptr;
}

std::size_t whole_frames(double frames) noexcept EVENFLOW_REALTIME
{
    return static_cast<std::size_t>(std::llround(std::max(frames, 0.0)));
}

} // namespace

TrackLaunches::Part TrackLaunches::part_of(const ClipNode& clip) noexcept EVENFLOW_REALTIME
{
    if (const auto* const notes = std::get_if<MidiClipNode>(&clip.content)) {
        return {.start = static_cast<double>(notes->start),
                .end = static_cast<double>(notes->segment_end()),
                .loop = notes->goes_round(),
                .loop_begin = static_cast<double>(notes->loop_begin)};
    }
    const StretchPlan* const plan = std::get<AudioClipNode>(clip.content).settings.stretch;
    if (plan == nullptr) {
        return {};
    }
    const bool loop = plan->loop && plan->loop_end_tick - plan->loop_start_tick >= 1.0;
    return {.start = plan->start_tick,
            .end = plan->loop ? plan->loop_end_tick : plan->end_tick,
            .loop = loop,
            .loop_begin = plan->loop_start_tick};
}

PlayLength play_length(const ClipNode& clip, int times) noexcept
{
    if (plays_by_frames(clip)) {
        const AudioClipNode& audio = std::get<AudioClipNode>(clip.content);
        const std::size_t end =
            std::min(audio.settings.end, audio.audio != nullptr ? audio.audio->frames() : 0);
        return {.frames = static_cast<std::int64_t>(end - std::min(end, audio.settings.start))};
    }
    const TrackLaunches::Part part = TrackLaunches::part_of(clip);
    double length = part.end - part.start;
    if (part.loop) {
        length += (times - 1) * (part.end - part.loop_begin);
    }
    return {.ticks = std::max<Tick>(std::llround(length), 0)};
}

void TrackLaunches::come(const ClipNode* clip, Tick tick, std::optional<Tempo> tempo) noexcept
    EVENFLOW_REALTIME
{
    if ((clip != nullptr && !clip->active) || recording_ != nullptr) {
        return;
    }
    coming_ = {.kind = clip != nullptr ? Action::Kind::launch : Action::Kind::stop,
               .clip = clip != nullptr ? clip->id : ClipId{},
               .tick = tick,
               .tempo = tempo};
}

void TrackLaunches::ask(Action action, std::optional<Tick> asked,
                      const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME
{
    action.quantization = quantization;
    if (!asked) {
        waiting_ = action;
        waiting_.held = true;
    } else if (step(quantization) > 0) {
        waiting_ = action;
        waiting_.tick = next_launch_boundary(*asked, quantization, meter_);
    } else if (*asked > begins_) {
        waiting_ = action; // on that tick of the block
        waiting_.tick = *asked;
    } else {
        waiting_ = {};
        now_ = action;
    }
}

void TrackLaunches::launch(const ClipNode& clip, std::optional<Tick> asked,
                         const LaunchQuantization& quantization,
                         std::optional<Tempo> tempo, double velocity) noexcept
    EVENFLOW_REALTIME
{
    if (clip.active) {
        held_ = {};
        ask({.kind = Action::Kind::launch, .clip = clip.id, .tempo = tempo, .velocity = velocity},
            asked, quantization);
    }
}

void TrackLaunches::launch_from(const ClipNode& clip, std::optional<Tick> asked,
                              const LaunchQuantization& quantization, double place) noexcept
    EVENFLOW_REALTIME
{
    if (clip.active) {
        held_ = {};
        ask({.kind = Action::Kind::launch, .clip = clip.id, .place = place}, asked, quantization);
    }
}

void TrackLaunches::nudge(int steps, const LaunchQuantization& quantization,
                        const ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    // One that is replaced or stops now is not nudged.
    if (has_track_ && sound.playing() && now_.kind == Action::Kind::none) {
        const Tick between = step(quantization);
        nudge_ += steps * (between > 0 ? between : ticks_per_quarter_note / 4);
    }
}

Into TrackLaunches::into_place(const ClipNode& clip, double place) const noexcept EVENFLOW_REALTIME
{
    if (const auto* const notes = std::get_if<MidiClipNode>(&clip.content)) {
        return {.ticks = inside(place - static_cast<double>(notes->start), *notes)};
    }
    const ClipSettings& settings = std::get<AudioClipNode>(clip.content).settings;
    if (settings.stretch != nullptr) {
        // On a whole tick, as every start is.
        return {.ticks = inside(std::round(place) - settings.stretch->start_tick,
                                *settings.stretch)};
    }
    return {.frames = whole_frames(place * sample_rate_ - static_cast<double>(settings.start))};
}

void TrackLaunches::stop(std::optional<Tick> asked,
                       const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME
{
    held_ = {};
    ask({.kind = Action::Kind::stop}, asked, quantization);
}

void TrackLaunches::go_back(std::optional<Tick> asked,
                            const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME
{
    held_ = {};
    if (has_track_ || now_.kind != Action::Kind::none) {
        ask({.kind = Action::Kind::go_back}, asked, quantization);
    } else {
        waiting_ = {};
    }
}

void TrackLaunches::cancel() noexcept EVENFLOW_REALTIME
{
    waiting_ = {};
    held_ = {};
}

void TrackLaunches::Since::advance(std::size_t by, double ticks_per_frame) noexcept
    EVENFLOW_REALTIME
{
    if (rate != ticks_per_frame) {
        ticks += static_cast<double>(elapsed) * rate;
        elapsed = 0;
        rate = ticks_per_frame;
    }
    elapsed += by;
    frames += by;
}

Into TrackLaunches::Since::in(std::size_t ahead, const Pace& pace) const noexcept
    EVENFLOW_REALTIME
{
    Since then = *this;
    if (pace.changes()) {
        then.ticks += pace.after(static_cast<double>(ahead)).ticks;
        then.frames += ahead;
    } else {
        then.advance(ahead, pace.now());
    }
    return {.ticks = then.ticks + static_cast<double>(then.elapsed) * then.rate,
            .frames = then.frames};
}

bool TrackLaunches::takes_over(const ClipNode& clip, const Due& at) const noexcept EVENFLOW_REALTIME
{
    if (!clip.legato || !playing_.clip || *playing_.clip == clip.id || playing_.done) {
        return false;
    }
    // One that is over by then has no time to take over.
    return playing_.by_frames ? static_cast<std::size_t>(playing_.frames_left) > at.frame
                              : playing_.part.loop || playing_.pass_end > at.tick;
}

bool TrackLaunches::waits_to_launch(ClipId clip) const noexcept EVENFLOW_REALTIME
{
    const auto launches = [clip](const Action& action) noexcept {
        return action.kind == Action::Kind::launch && action.clip == clip;
    };
    return launches(waiting_) || launches(now_);
}

void TrackLaunches::press(const ClipNode& clip, std::optional<Tick> asked,
                        const ClipPlayer& sound, double velocity) noexcept EVENFLOW_REALTIME
{
    if (!clip.active) {
        return;
    }
    const LaunchQuantization& quantization = clip.launch_quantization;
    if (clip.launch_mode == LaunchMode::toggle) {
        const bool plays = sound.playing() == clip.id && now_.kind == Action::Kind::none;
        if (waits_to_launch(clip.id) || (plays && waiting_.kind == Action::Kind::stop)) {
            // Pressed again before its boundary: as if neither had been.
            waiting_ = {};
            now_ = {};
            held_ = {};
        } else if (plays) {
            stop(asked, quantization);
        } else {
            launch(clip, asked, quantization, std::nullopt, velocity);
        }
        return;
    }
    launch(clip, asked, quantization, std::nullopt, velocity);
    if (clip.launch_mode == LaunchMode::gate
        || (clip.launch_mode == LaunchMode::repeat && step(quantization) > 0)) {
        held_ = {.clip = clip.id, .mode = clip.launch_mode};
    }
}

void TrackLaunches::release(const ClipNode& clip, std::optional<Tick> asked,
                          const ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    if (held_.mode == LaunchMode::trigger || held_.clip != clip.id) {
        return;
    }
    const Held was = held_;
    held_ = {};
    if (was.mode == LaunchMode::repeat) {
        // It plays on. Before its first start it is a launch like any other.
        if (was.started) {
            waiting_ = {};
        }
    } else if (sound.playing() == clip.id) {
        stop(asked, clip.launch_quantization);
    } else if (waits_to_launch(clip.id)) {
        waiting_ = {};
        now_ = {};
    }
}

void TrackLaunches::follow_transport(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    begins_ = block.first_tick();
    if (block.halts()) {
        waiting_ = {};
        held_ = {};
        now_ = {.kind = Action::Kind::stop, .transports = true};
        draws_ = 0;
    }
    if (block.moved() != 0) {
        since_.tick += block.moved();
        playing_.started += block.moved();
        recorded_from_ += block.moved();
        playing_.pass_end += block.moved();
        if (waiting_.kind != Action::Kind::none) {
            waiting_.tick =
                next_launch_boundary(block.first_tick(), waiting_.quantization, block.meter());
        }
    }
    follow_meter(block);
    sample_rate_ = block.rate().sample_rate();
}

void TrackLaunches::follow_meter(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    if (block.meter() == meter_) {
        return;
    }
    meter_ = block.meter();
    if (waiting_.kind != Action::Kind::none && !waiting_.held) {
        waiting_.tick = next_launch_boundary(block.first_tick(), waiting_.quantization, meter_);
    }
}

void TrackLaunches::follow(std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME
{
    if (waiting_.kind == Action::Kind::launch && find_active(clips, waiting_.clip) == nullptr) {
        waiting_ = {};
    }
    if (held_.mode != LaunchMode::trigger && find_active(clips, held_.clip) == nullptr) {
        held_ = {};
    }
    if (recording_ != nullptr && find_active(clips, recording_->wanted().clip) == nullptr) {
        leave_recording();
    }
}

void TrackLaunches::leave_recording() noexcept EVENFLOW_REALTIME
{
    if (SlotRecording* const recording = std::exchange(recording_, nullptr)) {
        recording->end(recording->length(), recording->until_frame());
    }
}

void TrackLaunches::end_recording(const Due& at) noexcept EVENFLOW_REALTIME
{
    if (SlotRecording* const recording = std::exchange(recording_, nullptr)) {
        recording->end(at.tick - recorded_from_, frame_ + at.frame);
    }
}

bool TrackLaunches::record_clip(const ClipNode& clip, const Due& at,
                                ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    SlotRecording& recording = *clip.recording;
    if (recording_ != &recording) {
        if (recording.state() != SlotRecording::State::waits) {
            return false; // a clip by now, like any other
        }
        stop_clip(at, sound);
        recording_ = &recording;
        recorded_from_ = at.tick;
        recording.begin(frame_ + at.frame, since_.rate);
        return true;
    }
    end_recording(at);
    if (recording.state() != SlotRecording::State::ended) {
        return true; // on the tick on which it began
    }
    if (recording.then_stops()) {
        stop_clip(at, sound);
        return true;
    }
    if (const int late = recording.passes_late(); late > 0) {
        waiting_ = {.kind = Action::Kind::launch,
                    .clip = clip.id,
                    .tick = at.tick + late * recording.length()};
        return true;
    }
    return false;
}

TrackLaunches::Due TrackLaunches::due_at(const TransportBlock& block, Tick tick) noexcept
    EVENFLOW_REALTIME
{
    if (tick < block.first_tick()) {
        return {.tick = block.first_tick(), .frame = 0}; // late: at once
    }
    return {.tick = tick, .frame = block.contains(tick) ? block.sample_offset(tick) : not_due};
}

void TrackLaunches::find_end(Tick at, double place) noexcept EVENFLOW_REALTIME
{
    const Part& part = playing_.part;
    if (part.loop && place >= part.end) {
        place = part.loop_begin + std::fmod(place - part.loop_begin, part.end - part.loop_begin);
    }
    playing_.pass_end = at + std::max<Tick>(std::llround(part.end - place), 0);
}

void TrackLaunches::nudge_clip(const ClipNode& clip, const TransportBlock& block,
                             ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    const Tick at = block.first_tick();
    if (const auto* const notes = std::get_if<MidiClipNode>(&clip.content)) {
        const double into =
            inside(sound.place() + static_cast<double>(nudge_ - notes->start), *notes);
        sound.nudge(Into{.ticks = into}, static_cast<double>(nudge_));
        // The next with Legato takes over from there (GRID-36).
        since_.tick -= nudge_;
        if (since_.tick > at) {
            since_.tick = at - static_cast<Tick>(std::llround(into));
        }
        find_end(at, static_cast<double>(notes->start) + into);
        return;
    }
    const double rate = block.rate().ticks_per_sample();
    const ClipSettings& settings = std::get<AudioClipNode>(clip.content).settings;
    if (const StretchPlan* const plan = settings.stretch) {
        const double into =
            inside(sound.place() + static_cast<double>(nudge_) - plan->start_tick, *plan);
        sound.nudge(Into{.ticks = into}, static_cast<double>(nudge_));
        Into since = since_.in(0, Pace(rate));
        since.ticks += static_cast<double>(nudge_);
        since_ = {.ticks = since.ticks < 0.0 ? into : since.ticks, .frames = since.frames};
        find_end(at, plan->start_tick + into);
        return;
    }
    const std::size_t into =
        whole_frames(sound.place() + static_cast<double>(nudge_) / rate
                     - static_cast<double>(settings.start));
    sound.nudge(Into{.frames = into}, static_cast<double>(nudge_) / rate);
    since_ = {.ticks = static_cast<double>(into) * rate, .frames = into};
    playing_.frames_left = sound.end_frame() - static_cast<std::int64_t>(settings.start + into);
}

void TrackLaunches::draw(const ClipNode& clip, std::span<const ClipNode> clips) noexcept
    EVENFLOW_REALTIME
{
    playing_.next = clip.next;
    playing_.drawn = clip.next.on ? draw_next(clip.next, static_cast<std::uint64_t>(clip.id),
                                               clips, draws_++)
                                   : NextActionNode::Choice{};
}

void TrackLaunches::look_at_clip(const TransportBlock& block, std::span<const ClipNode> clips,
                               ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    const ClipNode* const clip = playing_.clip ? find_active(clips, *playing_.clip) : nullptr;
    if (clip == nullptr) {
        playing_ = {};
        return;
    }
    const Tick now = block.first_tick();
    const bool sounds = sound.playing() == clip->id;
    const Part part = part_of(*clip);
    const bool by_frames = plays_by_frames(*clip);
    if (sounds) {
        const bool edited = part != playing_.part || by_frames != playing_.by_frames;
        playing_.part = part;
        playing_.by_frames = by_frames;
        if (by_frames) {
            playing_.frames_left = sound.frames_left();
        }
        if (nudge_ != 0 && now_.kind == Action::Kind::none) {
            nudge_clip(*clip, block, sound);
        } else if (edited && !by_frames) {
            find_end(now, sound.place());
        }
    } else {
        playing_.frames_left = 0;
        playing_.pass_end = std::min(playing_.pass_end, now);
    }
    if (clip->next != playing_.next) {
        const bool was_on = playing_.next.on;
        draw(*clip, clips); // anew (NEXT-7)
        if (!was_on || (clip->next.length > 0 && playing_.started + clip->next.length < now)) {
            // Its time begins now.
            playing_.started = now;
            playing_.passes = 0;
            playing_.done = !sounds;
        }
        playing_.passes = std::min(playing_.passes, clip->next.times - 1);
    }
}

std::optional<TrackLaunches::Due> TrackLaunches::next_due(const TransportBlock& block) const noexcept
    EVENFLOW_REALTIME
{
    const NextActionNode& next = playing_.next;
    if (!playing_.clip || !next.on) {
        return std::nullopt;
    }
    if (next.length > 0) {
        return due_at(block, playing_.started + next.length);
    }
    if (playing_.done) {
        return std::nullopt;
    }
    if (playing_.by_frames) {
        const std::int64_t left = std::max<std::int64_t>(playing_.frames_left, 0);
        TickPosition then = block.along().advance(block.start(), left);
        return Due{.tick = then.tick + (then.fraction > 0 ? 1 : 0),
                   .frame = left < block.frames() ? static_cast<std::size_t>(left) : not_due};
    }
    const Part& part = playing_.part;
    const Tick more = part.loop ? std::max(next.times - 1 - playing_.passes, 0)
                                      * std::llround(part.end - part.loop_begin)
                                : 0;
    return due_at(block, playing_.pass_end + more);
}

void TrackLaunches::start_clip(const ClipNode& clip, std::optional<double> place, const Due& at,
                             std::span<const ClipNode> clips, ClipPlayer& sound,
                             double velocity) noexcept EVENFLOW_REALTIME
{
    if (clip.recording != nullptr && record_clip(clip, at, sound)) {
        return;
    }
    end_recording(at);
    take_track(at, sound);
    const double rate = since_.rate;
    Into into;
    if (place) {
        into = into_place(clip, *place);
        since_ = {.ticks = into.ticks, .rate = rate, .frames = into.frames};
        since_.tick = at.tick - static_cast<Tick>(std::llround(into.ticks));
    } else if (takes_over(clip, at)) {
        into = std::holds_alternative<MidiClipNode>(clip.content)
                   ? Into{.ticks = static_cast<double>(at.tick - since_.tick)}
                   : since_.in(0, Pace(rate));
    } else {
        since_ = {.rate = rate, .tick = at.tick};
    }
    sound.change({.frame = static_cast<std::uint32_t>(at.frame),
                  .starts = true,
                  .tick = at.tick,
                  .clip = clip.id,
                  .into = into,
                  .velocity = velocity,
                  .grid = true});
    playing_ = {.clip = clip.id,
                .part = part_of(clip),
                .by_frames = plays_by_frames(clip),
                .started = at.tick};
    if (playing_.by_frames) {
        const AudioClipNode& audio = std::get<AudioClipNode>(clip.content);
        const std::size_t end =
            std::min(audio.settings.end, audio.audio != nullptr ? audio.audio->frames() : 0);
        playing_.frames_left = static_cast<std::int64_t>(at.frame) + static_cast<std::int64_t>(end)
                               - static_cast<std::int64_t>(audio.settings.start + into.frames);
    } else {
        find_end(at.tick, playing_.part.start + into.ticks);
    }
    draw(clip, clips);
}

void TrackLaunches::stop_clip(const Due& at, ClipPlayer& sound, bool goes_back) noexcept
    EVENFLOW_REALTIME
{
    end_recording(at);
    take_track(at, sound);
    sound.change({.frame = static_cast<std::uint32_t>(at.frame),
                  .tick = at.tick,
                  .grid = true,
                  .goes_back = goes_back});
    playing_ = {};
}

void TrackLaunches::take_track(const Due& at, ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    if (!has_track_) {
        sound.drop_from(at.frame);
        has_track_ = true;
        changed_at_ = changed_at_ ? std::nullopt : std::optional(at.frame);
    }
}

void TrackLaunches::carry_out(const Action& action, const Due& at,
                            std::span<const ClipNode> clips, ClipPlayer& sound,
                            const Timeline& timeline) noexcept EVENFLOW_REALTIME
{
    if (action.kind == Action::Kind::stop) {
        stop_clip(at, sound);
    } else if (action.kind == Action::Kind::go_back) {
        if (!has_track_) {
            return;
        }
        stop_clip(at, sound, true);
        has_track_ = false;
        changed_at_ = changed_at_ ? std::nullopt : std::optional(at.frame);
        if (timeline.runs != nullptr) {
            timeline.follower.join(timeline.block, at.tick, at.frame, *timeline.runs, sound);
        }
    } else if (const ClipNode* const clip = find_clip(clips, action.clip)) {
        start_clip(*clip, action.place, at, clips, sound, action.velocity);
    }
}

void TrackLaunches::do_next(const Due& at, std::span<const ClipNode> clips,
                          ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    using Kind = NextActionNode::Choice::Kind;
    if (playing_.drawn.kind == Kind::stop) {
        stop_clip(at, sound);
        return;
    }
    const ClipNode* const next =
        playing_.drawn.kind == Kind::launch ? find_active(clips, ClipId{playing_.drawn.target}) : nullptr;
    if (next != nullptr) {
        start_clip(*next, std::nullopt, at, clips, sound);
        return;
    }
    // Play on: the time starts again, and with it the chance.
    const Part& part = playing_.part;
    if (playing_.by_frames || !part.loop) {
        playing_.done = playing_.next.length == 0;
    } else {
        while (playing_.pass_end <= at.tick) {
            playing_.pass_end += std::llround(part.end - part.loop_begin);
        }
    }
    playing_.started = at.tick;
    playing_.passes = 0;
    if (const ClipNode* const clip = find_clip(clips, *playing_.clip)) {
        draw(*clip, clips);
    }
}

void TrackLaunches::begin_block(const TransportBlock& block, std::span<const ClipNode> clips,
                              ClipPlayer& sound, TimelineFollower& follower,
                              const TimelineRuns* runs, std::uint64_t device_frame) noexcept
    EVENFLOW_REALTIME
{
    frame_ = device_frame;
    const Timeline timeline{.block = block, .follower = follower, .runs = runs};
    changed_at_.reset();
    if (!block.playing()) {
        if (!waiting_.held || !block.launches_wait()) {
            waiting_ = {};
            held_ = {};
        }
        now_ = {.kind = Action::Kind::stop, .transports = true};
        draws_ = 0;
        leave_recording();
    } else if (waiting_.held) {
        waiting_.tick = next_launch_boundary(block.first_tick(), waiting_.quantization, meter_);
        waiting_.held = false;
    } else if (now_.kind == Action::Kind::launch && waiting_.kind == Action::Kind::none
               && block.lead_in() > 0) {
        // At once is when the transport starts.
        waiting_ = now_;
        waiting_.tick = block.first_tick();
        now_ = {};
    }
    // With the Timeline, that follows the transport by itself. The user's stop takes a Track
    // off it, whether anything plays or not (GRID-65).
    if (now_.kind == Action::Kind::stop && recording_ == nullptr
        && (now_.transports ? !has_track_ || !sound.playing()
                            : has_track_ && !sound.playing())) {
        now_ = {};
        playing_ = {};
    }
    look_at_clip(block, clips, sound);
    nudge_ = 0; // or a launch undoes it (GRID-52)
    const double rate = block.rate().ticks_per_sample();
    since_.advance(0, rate);
    if (recording_ != nullptr && recording_->stops()) {
        now_ = {.kind = Action::Kind::stop};
    } else if (recording_ != nullptr) {
        recording_->go_on(block.first_tick() - recorded_from_, frame_, rate);
    }
    std::size_t at = 0; // how far since_ has come
    const auto come_to = [&](std::size_t frame) noexcept EVENFLOW_REALTIME {
        since_.advance(frame - at, rate);
        at = frame;
    };
    if (now_.kind != Action::Kind::none) {
        carry_out(now_, {.tick = block.first_tick(), .frame = 0}, clips, sound,
                  timeline);
        now_ = {};
        if (coming_.tick <= block.first_tick()) {
            coming_ = {};
        }
    }
    while (block.playing() && sound.has_room()) {
        const Due by_hand = waiting_.kind != Action::Kind::none ? due_at(block, waiting_.tick)
                                                                : Due{};
        // One of so many bars ends by itself, as if it had been launched again (GRID-73).
        const Due full = recording_ != nullptr && recording_->wanted().length > 0
                             ? due_at(block, recorded_from_ + recording_->wanted().length)
                             : Due{};
        if (full.frame != not_due && (by_hand.frame == not_due || full.tick < by_hand.tick)) {
            come_to(std::max(at, full.frame));
            if (const ClipNode* const clip = find_clip(clips, recording_->wanted().clip)) {
                const Action waits = waiting_;
                start_clip(*clip, std::nullopt, full, clips, sound);
                if (waits.kind != Action::Kind::none) {
                    // What the user asked for goes before its own start, if that is late.
                    waiting_ = waits;
                }
            } else {
                end_recording(full);
            }
            continue;
        }
        const bool comes = coming_.kind != Action::Kind::none;
        const Due scene = comes ? due_at(block, coming_.tick) : Due{};
        Due next = next_due(block).value_or(Due{});
        if (comes && next.tick >= coming_.tick) {
            next = {}; // dropped for the Scene's (NEXT-12)
        }
        if (std::min({by_hand.frame, scene.frame, next.frame}) == not_due) {
            break;
        }
        if (scene.frame < by_hand.frame && scene.frame <= next.frame) {
            come_to(std::max(at, scene.frame));
            const Action by_itself = std::exchange(coming_, {});
            if (recording_ == nullptr) {
                carry_out(by_itself, scene, clips, sound, timeline);
            }
            continue;
        }
        // Both at once: what is replaced has no say any more (NEXT-8).
        if (by_hand.frame > next.frame) {
            come_to(std::max(at, next.frame));
            do_next(next, clips, sound);
            continue;
        }
        come_to(std::max(at, by_hand.frame));
        const Action due = std::exchange(waiting_, {});
        carry_out(due, by_hand, clips, sound, timeline);
        if (coming_.tick <= by_hand.tick) {
            coming_ = {};
        }
        if (held_.mode == LaunchMode::repeat && due.kind == Action::Kind::launch
            && due.clip == held_.clip) {
            held_.started = true;
            waiting_ = due;
            waiting_.tick += step(due.quantization);
        }
    }
    come_to(block.frames());
    if (!playing_.by_frames && playing_.part.loop) {
        while (playing_.pass_end < block.end_tick()) {
            ++playing_.passes;
            playing_.pass_end += std::llround(playing_.part.end - playing_.part.loop_begin);
        }
    }
    if (recording_ != nullptr) {
        recording_->come_to(block.end_tick() - recorded_from_, frame_ + block.frames());
    }
    look_ahead(block, clips, sound);
    coming_ = {};
}

void TrackLaunches::look_ahead(const TransportBlock& block, std::span<const ClipNode> clips,
                             ClipPlayer& sound) noexcept EVENFLOW_REALTIME
{
    next_clip_.reset();
    next_left_.reset();
    waits_left_.reset();
    if (!block.playing()) {
        sound.get_ready(std::nullopt);
        return;
    }
    if (waiting_.kind != Action::Kind::none && !waiting_.held) {
        waits_left_ = std::max<Tick>(waiting_.tick - block.end_tick(), 0);
    }
    const auto frames_to = [&](Tick tick) noexcept EVENFLOW_REALTIME {
        return std::max<std::int64_t>(
            block.along().samples_until(block.start(), tick, preparation_frames + block.frames())
                - block.frames(),
            0);
    };
    // A Scene's own tempo counts where the song has no changes.
    const auto pace_at = [&](const std::optional<Tempo>& tempo) noexcept EVENFLOW_REALTIME {
        return tempo && block.song() == nullptr
                   ? std::optional<Pace>(
                         TickRate(block.rate().sample_rate(), *tempo).ticks_per_sample())
                   : std::nullopt;
    };
    const ClipNode* ahead = nullptr;
    std::optional<double> place;
    Due due;
    std::int64_t lead = preparation_frames;
    std::optional<Pace> pace; // or as the song goes on
    if (const std::optional<Due> next = next_due(block)) {
        next_left_ = std::max<Tick>(next->tick - block.end_tick(), 0);
        const ClipNode* const clip = playing_.drawn.kind == NextActionNode::Choice::Kind::launch
                                         ? find_active(clips, ClipId{playing_.drawn.target})
                                         : nullptr;
        if (clip != nullptr && *next_left_ <= meter_.signature.ticks_per_bar()) {
            next_clip_ = clip->id;
        }
        const std::int64_t left = playing_.by_frames && playing_.next.length == 0
                                      ? playing_.frames_left - block.frames()
                                      : frames_to(next->tick);
        if (clip != nullptr && left < lead) {
            lead = std::max<std::int64_t>(left, 0);
            ahead = clip;
            due = *next;
        }
        if (coming_.kind != Action::Kind::none && next->tick >= coming_.tick) {
            next_clip_.reset();
            ahead = nullptr;
            lead = preparation_frames;
        }
    }
    if (coming_.kind == Action::Kind::launch) {
        const ClipNode* const clip = find_active(clips, coming_.clip);
        if (clip != nullptr
            && coming_.tick - block.end_tick() <= meter_.signature.ticks_per_bar()) {
            next_clip_ = clip->id;
        }
        if (const std::int64_t left = frames_to(coming_.tick);
            clip != nullptr && left < preparation_frames && (ahead == nullptr || left <= lead)) {
            lead = left;
            ahead = clip;
            due.tick = coming_.tick;
            pace = pace_at(coming_.tempo);
        }
    }
    if (waiting_.kind == Action::Kind::launch && !waiting_.held) {
        if (const std::int64_t left = frames_to(waiting_.tick);
            left < preparation_frames && (ahead == nullptr || left <= lead)) {
            lead = left;
            ahead = find_clip(clips, waiting_.clip);
            if (ahead != nullptr && ahead->recording != nullptr) {
                ahead = nullptr; // it begins to be recorded, or comes out of memory
            }
            place = waiting_.place;
            due.tick = waiting_.tick;
            pace = pace_at(waiting_.tempo);
        }
    }
    if (ahead == nullptr) {
        sound.get_ready(std::nullopt);
        return;
    }
    due.frame = block.frames() + static_cast<std::size_t>(lead);
    const Pace after_block =
        Pace(block.rate(), block.song(), block.start(), block.loop()).later(block.frames());
    sound.get_ready(ClipPlayer::Ahead{
        .clip = ahead->id,
        .lead = static_cast<std::size_t>(lead),
        .pace = pace,
        .into = place                     ? into_place(*ahead, *place)
                : takes_over(*ahead, due) ? since_.in(static_cast<std::size_t>(lead), after_block)
                                          : Into{}});
}


std::optional<ClipId> TrackLaunches::pending() const noexcept EVENFLOW_REALTIME
{
    return waiting_.kind == Action::Kind::launch ? std::optional(waiting_.clip) : next_clip_;
}

std::optional<Tick> TrackLaunches::pending_left() const noexcept EVENFLOW_REALTIME
{
    if (waiting_.kind == Action::Kind::launch) {
        return waits_left_;
    }
    return next_clip_ ? next_left_ : std::nullopt;
}

} // namespace evenflow::engine
