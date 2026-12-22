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

std::size_t whole_frames(double frames) noexcept EVENFLOW_REALTIME
{
    return static_cast<std::size_t>(std::llround(std::max(frames, 0.0)));
}

} // namespace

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
        return {.ticks = inside(place - settings.stretch->start_tick, *settings.stretch)};
    }
    return {.frames = whole_frames(place * sample_rate_ - static_cast<double>(settings.start))};
}

void TrackPlayer::nudge_audio(std::span<const ClipNode> clips, std::size_t fade_frames,
                              double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    const auto by = static_cast<double>(std::exchange(nudge_, 0));
    const ClipNode* const clip = find_clip(clips, audio_.playing().clip);
    const auto* const audio =
        clip != nullptr ? std::get_if<AudioClipNode>(&clip->content) : nullptr;
    if (audio_.playing().audio == nullptr || audio == nullptr) {
        return;
    }
    // The next with Legato takes over from there (GRID-36).
    Into since = since_.in(0, ticks_per_frame);
    since.ticks += by;
    Into into;
    if (const StretchPlan* const plan = audio->settings.stretch) {
        into.ticks = inside(audio_.place() + by - plan->start_tick, *plan);
        if (since.ticks < 0.0) {
            since.ticks = into.ticks;
        }
    } else {
        into.frames = whole_frames(audio_.place() + by / ticks_per_frame
                                   - static_cast<double>(audio->settings.start));
        since = {.ticks = static_cast<double>(into.frames) * ticks_per_frame,
                 .frames = into.frames};
    }
    since_ = {.ticks = since.ticks, .frames = since.frames};
    audio_.start(clip->id, *audio, fade_frames, into);
}

void TrackPlayer::nudge_midi(std::span<const ClipNode> clips, Tick at, BlockNotes& out) noexcept
    EVENFLOW_REALTIME
{
    const Tick by = std::exchange(nudge_, 0);
    const ClipNode* const clip =
        midi_.is_playing() ? find_clip(clips, midi_.playing_clip()) : nullptr;
    const auto* const notes = clip != nullptr ? std::get_if<MidiClipNode>(&clip->content) : nullptr;
    if (notes == nullptr) {
        return;
    }
    const auto into = static_cast<Tick>(
        std::llround(inside(static_cast<double>(midi_.place() + by - notes->start), *notes)));
    since_.tick = std::min(since_.tick, at) - by;
    if (since_.tick > at) {
        since_.tick = at - into;
    }
    midi_.start(clip->id, *notes, at, 0, out, into);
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

bool TrackPlayer::takes_over(const ClipNode& clip) const noexcept EVENFLOW_REALTIME
{
    const std::optional<ClipId> now = playing();
    return clip.legato && now && *now != clip.id;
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

void TrackPlayer::repeat(const Action& done) noexcept EVENFLOW_REALTIME
{
    due_in_ = not_due;
    if (held_.mode != LaunchMode::repeat || done.kind != Action::Kind::launch
        || done.clip != held_.clip) {
        return;
    }
    held_.started = true;
    waiting_ = done;
    waiting_.tick += step(done.quantization);
    if (due_change_ + 1 < change_count_) {
        due_in_ = changes_[due_change_ + 1].frame - changes_[due_change_].frame;
        ++due_change_;
    }
}

void TrackPlayer::follow_transport(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    if (block.halts()) {
        waiting_ = {};
        held_ = {};
        now_ = {.kind = Action::Kind::stop};
    }
    if (block.moved() != 0) {
        midi_.move(block.moved());
        since_.tick += block.moved();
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
    const ClipId prepared = audio_.prepared().clip;
    const ClipNode* const next =
        waiting_.kind == Action::Kind::launch && waiting_.clip == prepared
            ? find_active(clips, prepared)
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
    due_in_ = not_due;
    lead_ = not_due;
}

void TrackPlayer::begin_block(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    if (!block.playing()) {
        if (!waiting_.held || !block.launches_wait()) {
            waiting_ = {};
            held_ = {};
        }
        now_ = {.kind = Action::Kind::stop};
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
    }
    due_in_ = not_due;
    lead_ = not_due;
    block_left_ = block.frames();
    change_count_ = 0;
    if (now_.kind != Action::Kind::none) {
        changes_[change_count_++] = {.frame = 0, .starts = now_.kind == Action::Kind::launch};
    }
    if (waiting_.kind != Action::Kind::launch || waiting_.clip != audio_.prepared().clip) {
        audio_.drop_prepared();
    }
    if (waiting_.kind == Action::Kind::none || waiting_.held) {
        return;
    }
    if (waiting_.tick < block.first_tick()) {
        due_in_ = 0; // overdue, which consecutive blocks never allow: at once
    } else if (block.contains(waiting_.tick)) {
        due_in_ = block.sample_offset(waiting_.tick);
    }
    if (due_in_ != not_due) {
        due_change_ = change_count_;
        changes_[change_count_++] = {.frame = static_cast<std::uint32_t>(due_in_),
                                     .starts = waiting_.kind == Action::Kind::launch};
        if (held_.mode == LaunchMode::repeat && waiting_.kind == Action::Kind::launch) {
            const Tick between = step(waiting_.quantization);
            for (Tick tick = waiting_.tick + between;
                 block.contains(tick) && change_count_ < max_changes; tick += between) {
                changes_[change_count_++] = {
                    .frame = static_cast<std::uint32_t>(block.sample_offset(tick)),
                    .starts = true};
            }
        }
    } else if (waiting_.kind == Action::Kind::launch) {
        // At this tempo.
        const std::int64_t lead =
            block.rate().samples_until(block.start(), waiting_.tick) - block.frames();
        if (lead < preparation_frames) {
            lead_ = static_cast<std::size_t>(std::max<std::int64_t>(lead, 0));
            lead_rate_ = waiting_.tempo ? TickRate(block.rate().sample_rate(), *waiting_.tempo)
                                              .ticks_per_sample()
                                        : 0.0;
        }
    }
}

void TrackPlayer::carry_out(Action& action, std::span<const ClipNode> clips,
                            std::size_t fade_frames, double ticks_per_frame) noexcept
    EVENFLOW_REALTIME
{
    const ClipNode* const clip = find_clip(clips, action.clip);
    if (action.kind == Action::Kind::stop) {
        audio_.stop(fade_frames);
    } else if (clip != nullptr) {
        if (const auto* const audio = std::get_if<AudioClipNode>(&clip->content)) {
            if (action.place) {
                const Into into = into_place(*clip, *action.place);
                since_ = {.ticks = into.ticks, .frames = into.frames};
            } else if (!takes_over(*clip)) {
                since_ = {};
            }
            audio_.start(clip->id, *audio, fade_frames, since_.in(0, ticks_per_frame));
        }
    }
    action = {};
}

void TrackPlayer::carry_out(Action& action, std::span<const ClipNode> clips, Tick at,
                            std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    const ClipNode* const clip = find_clip(clips, action.clip);
    if (action.kind == Action::Kind::stop) {
        midi_.stop(frame, out);
    } else if (clip != nullptr) {
        if (const auto* const notes = std::get_if<MidiClipNode>(&clip->content)) {
            if (action.place) {
                const double into = into_place(*clip, *action.place).ticks;
                since_ = {.tick = at - static_cast<Tick>(std::llround(into))};
            } else if (!takes_over(*clip)) {
                since_ = {.tick = at};
            }
            midi_.start(clip->id, *notes, at, frame, out, at - since_.tick);
        }
    }
    action = {};
}

void TrackPlayer::render_midi(const TransportBlock& block, std::span<const ClipNode> clips,
                              BlockNotes& out) noexcept EVENFLOW_REALTIME
{
    const auto play = [&](Tick from, Tick to) noexcept EVENFLOW_REALTIME {
        const ClipNode* const clip =
            midi_.is_playing() ? find_clip(clips, midi_.playing_clip()) : nullptr;
        const auto* const notes =
            clip != nullptr ? std::get_if<MidiClipNode>(&clip->content) : nullptr;
        if (notes != nullptr) {
            midi_.render(block, from, to, *notes, out);
        }
    };
    Tick from = block.first_tick();
    if (now_.kind != Action::Kind::none) {
        carry_out(now_, clips, from, 0, out);
        nudge_ = 0; // a launch undoes it (GRID-52)
    } else if (nudge_ != 0) {
        nudge_midi(clips, from, out);
    }
    while (due_in_ != not_due) {
        // Up to the boundary as before, then from its tick on as the action
        // leaves the track (GRID-2).
        const Tick boundary = std::max(from, waiting_.tick);
        play(from, boundary);
        const Action due = waiting_;
        carry_out(waiting_, clips, boundary, changes_[due_change_].frame, out);
        repeat(due);
        from = boundary;
    }
    play(from, block.end_tick());
}

void TrackPlayer::render_audio(std::span<const ClipNode> clips, double* left, double* right,
                               std::size_t frames, std::size_t fade_frames,
                               double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    if (now_.kind != Action::Kind::none) {
        carry_out(now_, clips, fade_frames, ticks_per_frame);
        nudge_ = 0; // a launch undoes it (GRID-52)
    } else if (nudge_ != 0) {
        nudge_audio(clips, fade_frames, ticks_per_frame);
    }
    std::size_t before = 0;
    while (due_in_ < frames - before) { // not_due is more than any
        // Up to the boundary as before, then from its sample on as the action
        // leaves the track (GRID-2).
        audio_.render(left + before, right + before, due_in_, fade_frames, ticks_per_frame);
        since_.advance(due_in_, ticks_per_frame);
        before += due_in_;
        const Action due = waiting_;
        carry_out(waiting_, clips, fade_frames, ticks_per_frame);
        repeat(due);
    }
    if (due_in_ != not_due) {
        due_in_ -= frames - before;
    }
    audio_.render(left + before, right + before, frames - before, fade_frames, ticks_per_frame);
    since_.advance(frames - before, ticks_per_frame);
    block_left_ -= std::min(block_left_, frames);
    audio_.feed_ahead(frames, ticks_per_frame);
    if (lead_ != not_due) {
        const ClipNode* const clip = find_clip(clips, waiting_.clip);
        const auto* const audio =
            clip != nullptr ? std::get_if<AudioClipNode>(&clip->content) : nullptr;
        if (audio != nullptr) {
            audio_.prepare(clip->id, *audio, frames, lead_,
                           lead_rate_ > 0.0 ? lead_rate_ : ticks_per_frame,
                           waiting_.place      ? into_place(*clip, *waiting_.place)
                           : takes_over(*clip) ? since_.in(block_left_ + lead_, ticks_per_frame)
                                               : Into{});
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
    return waiting_.kind == Action::Kind::launch ? std::optional(waiting_.clip) : std::nullopt;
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
