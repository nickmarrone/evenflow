// SPDX-License-Identifier: AGPL-3.0-or-later

#include "track_player.hpp"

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

const ClipNode* find_clip(std::span<const ClipNode> clips, ClipId id) noexcept EVENFLOW_REALTIME
{
    for (const ClipNode& clip : clips) {
        if (clip.id == id) {
            return &clip;
        }
    }
    return nullptr;
}

// The clip, if an edit left it playable.
const ClipNode* find_active(std::span<const ClipNode> clips, ClipId id) noexcept EVENFLOW_REALTIME
{
    const ClipNode* const clip = find_clip(clips, id);
    return clip != nullptr && clip->active ? clip : nullptr;
}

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
    return inside(into, clip.loop, static_cast<double>(clip.loop_end - clip.loop_begin));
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

TrackPlayer::Part TrackPlayer::part_of(const ClipNode& clip) noexcept EVENFLOW_REALTIME
{
    if (const auto* const notes = std::get_if<MidiClipNode>(&clip.content)) {
        return {.start = static_cast<double>(notes->start),
                .end = static_cast<double>(notes->segment_end()),
                .loop = notes->loop && notes->loop_end > notes->loop_begin,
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
    const TrackPlayer::Part part = TrackPlayer::part_of(clip);
    double length = part.end - part.start;
    if (part.loop) {
        length += (times - 1) * (part.end - part.loop_begin);
    }
    return {.ticks = std::max<Tick>(std::llround(length), 0)};
}

void TrackPlayer::come(const ClipNode* clip, Tick tick, std::optional<Tempo> tempo) noexcept
    EVENFLOW_REALTIME
{
    if (clip != nullptr && !clip->active) {
        return;
    }
    coming_ = {.kind = clip != nullptr ? Action::Kind::launch : Action::Kind::stop,
               .clip = clip != nullptr ? clip->id : ClipId{},
               .tick = tick,
               .tempo = tempo};
}

void TrackPlayer::ask(Action action, std::optional<Tick> asked,
                      const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME
{
    action.quantization = quantization;
    if (!asked) {
        waiting_ = action;
        waiting_.held = true;
    } else if (step(quantization) > 0) {
        waiting_ = action;
        waiting_.tick = next_launch_boundary(*asked, quantization, meter_);
    } else {
        waiting_ = {};
        now_ = action;
    }
}

void TrackPlayer::launch(const ClipNode& clip, std::optional<Tick> asked,
                         const LaunchQuantization& quantization,
                         std::optional<Tempo> tempo) noexcept EVENFLOW_REALTIME
{
    if (clip.active) {
        held_ = {};
        ask({.kind = Action::Kind::launch, .clip = clip.id, .tempo = tempo}, asked,
            quantization);
    }
}

void TrackPlayer::launch_from(const ClipNode& clip, std::optional<Tick> asked,
                              const LaunchQuantization& quantization, double place) noexcept
    EVENFLOW_REALTIME
{
    if (clip.active) {
        held_ = {};
        ask({.kind = Action::Kind::launch, .clip = clip.id, .place = place}, asked, quantization);
    }
}

void TrackPlayer::nudge(int steps, const LaunchQuantization& quantization) noexcept
    EVENFLOW_REALTIME
{
    // One that is replaced or stops now is not nudged.
    if (playing() && now_.kind == Action::Kind::none) {
        const Tick between = step(quantization);
        nudge_ += steps * (between > 0 ? between : ticks_per_quarter_note / 4);
    }
}

Into TrackPlayer::into_place(const ClipNode& clip, double place) const noexcept EVENFLOW_REALTIME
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

void TrackPlayer::stop(std::optional<Tick> asked,
                       const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME
{
    held_ = {};
    ask({.kind = Action::Kind::stop}, asked, quantization);
}

void TrackPlayer::cancel() noexcept EVENFLOW_REALTIME
{
    waiting_ = {};
    held_ = {};
}

void TrackPlayer::Since::advance(std::size_t by, double ticks_per_frame) noexcept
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

Into TrackPlayer::Since::in(std::size_t ahead, double ticks_per_frame) const noexcept
    EVENFLOW_REALTIME
{
    Since then = *this;
    then.advance(ahead, ticks_per_frame);
    return {.ticks = then.ticks + static_cast<double>(then.elapsed) * then.rate,
            .frames = then.frames};
}

bool TrackPlayer::takes_over(const ClipNode& clip, const Due& at) const noexcept EVENFLOW_REALTIME
{
    if (!clip.legato || !playing_.clip || *playing_.clip == clip.id || playing_.done) {
        return false;
    }
    // One that is over by then has no time to take over.
    return playing_.by_frames ? static_cast<std::size_t>(playing_.frames_left) > at.frame
                              : playing_.part.loop || playing_.pass_end > at.tick;
}

bool TrackPlayer::waits_to_launch(ClipId clip) const noexcept EVENFLOW_REALTIME
{
    const auto launches = [clip](const Action& action) noexcept {
        return action.kind == Action::Kind::launch && action.clip == clip;
    };
    return launches(waiting_) || launches(now_);
}

void TrackPlayer::press(const ClipNode& clip, std::optional<Tick> asked) noexcept
    EVENFLOW_REALTIME
{
    if (!clip.active) {
        return;
    }
    const LaunchQuantization& quantization = clip.launch_quantization;
    if (clip.launch_mode == LaunchMode::toggle) {
        const bool plays = playing() == clip.id && now_.kind == Action::Kind::none;
        if (waits_to_launch(clip.id) || (plays && waiting_.kind == Action::Kind::stop)) {
            // Pressed again before its boundary: as if neither had been.
            waiting_ = {};
            now_ = {};
            held_ = {};
        } else if (plays) {
            stop(asked, quantization);
        } else {
            launch(clip, asked, quantization);
        }
        return;
    }
    launch(clip, asked, quantization);
    if (clip.launch_mode == LaunchMode::gate
        || (clip.launch_mode == LaunchMode::repeat && step(quantization) > 0)) {
        held_ = {.clip = clip.id, .mode = clip.launch_mode};
    }
}

void TrackPlayer::release(const ClipNode& clip, std::optional<Tick> asked) noexcept
    EVENFLOW_REALTIME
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
    } else if (playing() == clip.id) {
        stop(asked, clip.launch_quantization);
    } else if (waits_to_launch(clip.id)) {
        waiting_ = {};
        now_ = {};
    }
}

void TrackPlayer::follow_transport(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    if (block.halts()) {
        waiting_ = {};
        held_ = {};
        now_ = {.kind = Action::Kind::stop};
        draws_ = 0;
    }
    if (block.moved() != 0) {
        midi_.move(block.moved());
        since_.tick += block.moved();
        playing_.started += block.moved();
        playing_.pass_end += block.moved();
        if (waiting_.kind != Action::Kind::none) {
            waiting_.tick =
                next_launch_boundary(block.first_tick(), waiting_.quantization, block.meter());
        }
    }
    follow_meter(block);
    sample_rate_ = block.rate().sample_rate();
}

void TrackPlayer::follow_meter(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    if (block.meter() == meter_) {
        return;
    }
    meter_ = block.meter();
    if (waiting_.kind != Action::Kind::none && !waiting_.held) {
        waiting_.tick = next_launch_boundary(block.first_tick(), waiting_.quantization, meter_);
    }
}

void TrackPlayer::follow(std::span<const ClipNode> clips, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    if (waiting_.kind == Action::Kind::launch && find_active(clips, waiting_.clip) == nullptr) {
        waiting_ = {};
    }
    if (held_.mode != LaunchMode::trigger && find_active(clips, held_.clip) == nullptr) {
        held_ = {};
    }
    // Whether it is still to be launched begin_block() sees.
    const ClipNode* const next = audio_.prepared().audio != nullptr
                                     ? find_active(clips, audio_.prepared().clip)
                                     : nullptr;
    const auto* const next_audio =
        next != nullptr ? std::get_if<AudioClipNode>(&next->content) : nullptr;
    if (next_audio != nullptr) {
        audio_.follow_prepared(*next_audio);
    } else {
        audio_.drop_prepared();
    }
    const std::optional<ClipId> clip = playing();
    if (!clip) {
        return;
    }
    if (const ClipNode* const now = find_active(clips, *clip)) {
        if (const auto* const audio = std::get_if<AudioClipNode>(&now->content)) {
            audio_.follow(*audio, fade_frames);
        }
    } else {
        now_ = {.kind = Action::Kind::stop};
    }
}

void TrackPlayer::fade_out(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    audio_.stop(fade_frames);
    audio_.drop_prepared();
    now_ = {};
    waiting_ = {};
    held_ = {};
    playing_ = {};
    nudge_ = 0;
    nudged_.reset();
    change_count_ = 0;
    next_change_ = 0;
    lead_ = not_due;
}

TrackPlayer::Due TrackPlayer::due_at(const TransportBlock& block, Tick tick) noexcept
    EVENFLOW_REALTIME
{
    if (tick < block.first_tick()) {
        return {.tick = block.first_tick(), .frame = 0}; // late: at once
    }
    return {.tick = tick, .frame = block.contains(tick) ? block.sample_offset(tick) : not_due};
}

void TrackPlayer::find_end(Tick at, double place) noexcept EVENFLOW_REALTIME
{
    const Part& part = playing_.part;
    if (part.loop && place >= part.end) {
        place = part.loop_begin + std::fmod(place - part.loop_begin, part.end - part.loop_begin);
    }
    playing_.pass_end = at + std::max<Tick>(std::llround(part.end - place), 0);
}

void TrackPlayer::nudge_clip(const ClipNode& clip, const TransportBlock& block) noexcept
    EVENFLOW_REALTIME
{
    const Tick at = block.first_tick();
    if (const auto* const notes = std::get_if<MidiClipNode>(&clip.content)) {
        const double into =
            inside(static_cast<double>(midi_.place() + nudge_ - notes->start), *notes);
        nudged_ = Into{.ticks = into};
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
            inside(audio_.place() + static_cast<double>(nudge_) - plan->start_tick, *plan);
        nudged_ = Into{.ticks = into};
        Into since = since_.in(0, rate);
        since.ticks += static_cast<double>(nudge_);
        since_ = {.ticks = since.ticks < 0.0 ? into : since.ticks, .frames = since.frames};
        find_end(at, plan->start_tick + into);
        return;
    }
    const std::size_t into =
        whole_frames(audio_.place() + static_cast<double>(nudge_) / rate
                     - static_cast<double>(settings.start));
    nudged_ = Into{.frames = into};
    since_ = {.ticks = static_cast<double>(into) * rate, .frames = into};
    playing_.frames_left = static_cast<std::int64_t>(audio_.playing().end)
                           - static_cast<std::int64_t>(settings.start + into);
}

void TrackPlayer::draw(const ClipNode& clip, std::span<const ClipNode> clips) noexcept
    EVENFLOW_REALTIME
{
    playing_.next = clip.next;
    playing_.drawn = clip.next.on ? draw_next(clip.next, static_cast<std::uint64_t>(clip.id),
                                               clips, draws_++)
                                   : NextActionNode::Choice{};
}

void TrackPlayer::look_at_clip(const TransportBlock& block,
                               std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME
{
    const ClipNode* const clip = playing_.clip ? find_active(clips, *playing_.clip) : nullptr;
    if (clip == nullptr) {
        playing_ = {};
        return;
    }
    const Tick now = block.first_tick();
    const bool sounds = playing() == clip->id;
    const Part part = part_of(*clip);
    const bool by_frames = plays_by_frames(*clip);
    if (sounds) {
        const bool edited = part != playing_.part || by_frames != playing_.by_frames;
        playing_.part = part;
        playing_.by_frames = by_frames;
        if (by_frames) {
            playing_.frames_left = static_cast<std::int64_t>(audio_.playing().end)
                                   - static_cast<std::int64_t>(audio_.playing().position);
        }
        if (nudge_ != 0 && now_.kind == Action::Kind::none) {
            nudge_clip(*clip, block);
        } else if (edited && !by_frames) {
            find_end(now, midi_.is_playing() ? static_cast<double>(midi_.place())
                                             : audio_.place());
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

std::optional<TrackPlayer::Due> TrackPlayer::next_due(const TransportBlock& block) const noexcept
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
        TickPosition then = block.rate().advance(block.start(), left);
        return Due{.tick = then.tick + (then.fraction > 0 ? 1 : 0),
                   .frame = left < block.frames() ? static_cast<std::size_t>(left) : not_due};
    }
    const Part& part = playing_.part;
    const Tick more = part.loop ? std::max(next.times - 1 - playing_.passes, 0)
                                      * std::llround(part.end - part.loop_begin)
                                : 0;
    return due_at(block, playing_.pass_end + more);
}

void TrackPlayer::start_clip(const ClipNode& clip, std::optional<double> place, const Due& at,
                             std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME
{
    const double rate = since_.rate;
    Into into;
    if (place) {
        into = into_place(clip, *place);
        since_ = {.ticks = into.ticks, .rate = rate, .frames = into.frames};
        since_.tick = at.tick - static_cast<Tick>(std::llround(into.ticks));
    } else if (takes_over(clip, at)) {
        into = std::holds_alternative<MidiClipNode>(clip.content)
                   ? Into{.ticks = static_cast<double>(at.tick - since_.tick)}
                   : since_.in(0, rate);
    } else {
        since_ = {.rate = rate, .tick = at.tick};
    }
    changes_[change_count_++] = {.frame = static_cast<std::uint32_t>(at.frame),
                                 .starts = true,
                                 .tick = at.tick,
                                 .clip = clip.id,
                                 .into = into};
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

void TrackPlayer::stop_clip(const Due& at) noexcept EVENFLOW_REALTIME
{
    changes_[change_count_++] = {.frame = static_cast<std::uint32_t>(at.frame), .tick = at.tick};
    playing_ = {};
}

void TrackPlayer::carry_out(const Action& action, const Due& at,
                            std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME
{
    if (action.kind == Action::Kind::stop) {
        stop_clip(at);
    } else if (const ClipNode* const clip = find_clip(clips, action.clip)) {
        start_clip(*clip, action.place, at, clips);
    }
}

void TrackPlayer::do_next(const Due& at, std::span<const ClipNode> clips) noexcept
    EVENFLOW_REALTIME
{
    using Kind = NextActionNode::Choice::Kind;
    if (playing_.drawn.kind == Kind::stop) {
        stop_clip(at);
        return;
    }
    const ClipNode* const next =
        playing_.drawn.kind == Kind::launch ? find_active(clips, ClipId{playing_.drawn.target}) : nullptr;
    if (next != nullptr) {
        start_clip(*next, std::nullopt, at, clips);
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

void TrackPlayer::begin_block(const TransportBlock& block,
                              std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME
{
    if (!block.playing()) {
        if (!waiting_.held || !block.launches_wait()) {
            waiting_ = {};
            held_ = {};
        }
        now_ = {.kind = Action::Kind::stop};
        draws_ = 0;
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
    if (now_.kind == Action::Kind::stop && !playing()) {
        now_ = {};
        playing_ = {};
    }
    change_count_ = 0;
    next_change_ = 0;
    rendered_ = 0;
    nudged_.reset();
    look_at_clip(block, clips);
    nudge_ = 0; // or a launch undoes it (GRID-52)
    const double rate = block.rate().ticks_per_sample();
    since_.advance(0, rate);
    std::size_t at = 0; // how far since_ has come
    const auto come_to = [&](std::size_t frame) noexcept EVENFLOW_REALTIME {
        since_.advance(frame - at, rate);
        at = frame;
    };
    if (now_.kind != Action::Kind::none) {
        carry_out(now_, {.tick = block.first_tick(), .frame = 0}, clips);
        now_ = {};
        if (coming_.tick <= block.first_tick()) {
            coming_ = {};
        }
    }
    while (block.playing() && change_count_ < max_changes) {
        const Due by_hand = waiting_.kind != Action::Kind::none ? due_at(block, waiting_.tick)
                                                                : Due{};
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
            carry_out(std::exchange(coming_, {}), scene, clips);
            continue;
        }
        // Both at once: what is replaced has no say any more (NEXT-8).
        if (by_hand.frame > next.frame) {
            come_to(std::max(at, next.frame));
            do_next(next, clips);
            continue;
        }
        come_to(std::max(at, by_hand.frame));
        const Action due = waiting_;
        carry_out(due, by_hand, clips);
        if (coming_.tick <= by_hand.tick) {
            coming_ = {};
        }
        if (held_.mode == LaunchMode::repeat && due.kind == Action::Kind::launch
            && due.clip == held_.clip) {
            held_.started = true;
            waiting_.tick += step(due.quantization);
        } else {
            waiting_ = {};
        }
    }
    come_to(block.frames());
    if (!playing_.by_frames && playing_.part.loop) {
        while (playing_.pass_end < block.end_tick()) {
            ++playing_.passes;
            playing_.pass_end += std::llround(playing_.part.end - playing_.part.loop_begin);
        }
    }
    look_ahead(block, clips);
    coming_ = {};
}

void TrackPlayer::look_ahead(const TransportBlock& block, std::span<const ClipNode> clips) noexcept
    EVENFLOW_REALTIME
{
    next_clip_.reset();
    next_left_.reset();
    waits_left_.reset();
    lead_ = not_due;
    lead_rate_ = 0.0;
    ahead_ = {};
    if (!block.playing()) {
        audio_.drop_prepared();
        return;
    }
    if (waiting_.kind != Action::Kind::none && !waiting_.held) {
        waits_left_ = std::max<Tick>(waiting_.tick - block.end_tick(), 0);
    }
    const auto frames_to = [&](Tick tick) noexcept EVENFLOW_REALTIME {
        // At this tempo.
        return std::max<std::int64_t>(
            block.rate().samples_until(block.start(), tick) - block.frames(), 0);
    };
    const ClipNode* ahead = nullptr;
    std::optional<double> place;
    Due due;
    std::int64_t lead = preparation_frames;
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
            lead_rate_ = coming_.tempo ? TickRate(block.rate().sample_rate(), *coming_.tempo)
                                             .ticks_per_sample()
                                       : 0.0;
        }
    }
    if (waiting_.kind == Action::Kind::launch && !waiting_.held) {
        if (const std::int64_t left = frames_to(waiting_.tick);
            left < preparation_frames && (ahead == nullptr || left <= lead)) {
            lead = left;
            ahead = find_clip(clips, waiting_.clip);
            place = waiting_.place;
            due.tick = waiting_.tick;
            lead_rate_ = waiting_.tempo ? TickRate(block.rate().sample_rate(), *waiting_.tempo)
                                              .ticks_per_sample()
                                        : 0.0;
        }
    }
    if (ahead != nullptr) {
        lead_ = static_cast<std::size_t>(lead);
        due.frame = block.frames() + lead_;
        ahead_ = ahead->id;
        ahead_into_ = place                    ? into_place(*ahead, *place)
                      : takes_over(*ahead, due) ? since_.in(lead_, since_.rate)
                                               : Into{};
    }
    const ClipId prepared = audio_.prepared().clip;
    if (ahead_ != prepared
        && std::ranges::none_of(changes(), [&](const Change& change) noexcept {
               return change.starts && change.clip == prepared;
           })) {
        audio_.drop_prepared();
    }
}

void TrackPlayer::render_midi(const TransportBlock& block, std::span<const ClipNode> clips,
                              BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    const auto notes_of = [&](ClipId id) noexcept EVENFLOW_REALTIME {
        const ClipNode* const clip = find_clip(clips, id);
        return clip != nullptr ? std::get_if<MidiClipNode>(&clip->content) : nullptr;
    };
    const auto play = [&](Tick from, Tick to) noexcept EVENFLOW_REALTIME {
        const MidiClipNode* const notes =
            midi_.is_playing() ? notes_of(midi_.playing_clip()) : nullptr;
        if (notes != nullptr) {
            midi_.render(block, from, to, *notes, out);
        }
    };
    const auto start = [&](ClipId id, Tick at, std::uint32_t frame, const Into& into) noexcept
        EVENFLOW_REALTIME {
            if (const MidiClipNode* const notes = notes_of(id)) {
                midi_.start(id, *notes, at, frame, out,
                            static_cast<Tick>(std::llround(into.ticks)));
            }
        };
    Tick from = block.first_tick();
    if (nudged_ && midi_.is_playing()) {
        start(midi_.playing_clip(), from, 0, *nudged_);
        nudged_.reset();
    }
    for (; next_change_ < change_count_; ++next_change_) {
        // Up to it as before, then from its tick on as it leaves the track (GRID-2).
        const Change& change = changes_[next_change_];
        play(from, change.tick);
        if (change.starts) {
            start(change.clip, change.tick, change.frame, change.into);
        } else {
            midi_.stop(change.frame, out);
        }
        from = change.tick;
    }
    play(from, block.end_tick());
}

void TrackPlayer::render_audio(std::span<const ClipNode> clips, double* left, double* right,
                               std::size_t frames, std::size_t fade_frames,
                               double ticks_per_frame) noexcept EVENFLOW_REALTIME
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
    std::size_t done = 0;
    for (; next_change_ < change_count_ && changes_[next_change_].frame < rendered_ + frames;
         ++next_change_) {
        // Up to it as before, then from its sample on as it leaves the track (GRID-2).
        const Change& change = changes_[next_change_];
        const std::size_t before = change.frame - rendered_ - done;
        audio_.render(left + done, right + done, before, fade_frames, ticks_per_frame);
        done += before;
        if (!change.starts) {
            audio_.stop(fade_frames);
        } else if (const AudioClipNode* const audio = audio_of(change.clip)) {
            audio_.start(change.clip, *audio, fade_frames, change.into);
        }
    }
    audio_.render(left + done, right + done, frames - done, fade_frames, ticks_per_frame);
    rendered_ += frames;
    audio_.feed_ahead(frames, ticks_per_frame);
    if (lead_ != not_due) {
        if (const AudioClipNode* const audio = audio_of(ahead_)) {
            audio_.prepare(ahead_, *audio, frames, lead_,
                           lead_rate_ > 0.0 ? lead_rate_ : ticks_per_frame, ahead_into_);
        }
    }
}

std::optional<ClipId> TrackPlayer::playing() const noexcept EVENFLOW_REALTIME
{
    if (audio_.playing().audio != nullptr) {
        return audio_.playing().clip;
    }
    return midi_.is_playing() ? std::optional(midi_.playing_clip()) : std::nullopt;
}

std::optional<ClipId> TrackPlayer::pending() const noexcept EVENFLOW_REALTIME
{
    return waiting_.kind == Action::Kind::launch ? std::optional(waiting_.clip) : next_clip_;
}

std::optional<Tick> TrackPlayer::pending_left() const noexcept EVENFLOW_REALTIME
{
    if (waiting_.kind == Action::Kind::launch) {
        return waits_left_;
    }
    return next_clip_ ? next_left_ : std::nullopt;
}

std::optional<Tick> TrackPlayer::stop_left() const noexcept EVENFLOW_REALTIME
{
    // With nothing to stop, it makes no difference.
    return waiting_.kind == Action::Kind::stop && playing() ? waits_left_ : std::nullopt;
}

double TrackPlayer::progress(std::span<const ClipNode> clips) const noexcept EVENFLOW_REALTIME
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
