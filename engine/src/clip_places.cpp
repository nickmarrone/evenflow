// SPDX-License-Identifier: AGPL-3.0-or-later
#include "clip_places.hpp"

#include "clip_player.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <variant>

namespace evenflow::engine {

namespace {

// Of a frame, as what is added up block by block is wrong by less.
constexpr double slack = 1.0e-6;
// What the player came to differs by no more, in seconds, unless an edit put it elsewhere.
constexpr double most_apart = 0.01;

// What of a clip plays, in the ticks of ClipAutomation.
struct Course {
    double start = 0.0;
    double end = 0.0; // of the loop, if there is one
    bool loops = false;
    double loop_begin = 0.0;
    double per_frame = 0.0;
    double per_place = 1.0; // of what ClipPlayer::place() counts
    bool notes = false;
    bool by_frames = false; // it plays at its own speed

    // So far after its start.
    [[nodiscard]] double far_in(double ticks, std::size_t frames) const noexcept
        EVENFLOW_REALTIME
    {
        return by_frames ? static_cast<double>(frames) * per_place : ticks;
    }
};

Course course_of(const ClipNode& clip, const TransportBlock& block,
                 double seconds_per_frame) noexcept EVENFLOW_REALTIME
{
    const double by_tempo = block.rate().ticks_per_sample();
    if (const auto* const notes = std::get_if<MidiClipNode>(&clip.content)) {
        return {.start = static_cast<double>(notes->start),
                .end = static_cast<double>(notes->segment_end()),
                .loops = notes->loop && notes->loop_end > notes->loop_begin,
                .loop_begin = static_cast<double>(notes->loop_begin),
                .per_frame = block.playing() ? by_tempo : 0.0,
                .notes = true};
    }
    const AudioClipNode& audio = *std::get_if<AudioClipNode>(&clip.content);
    if (const StretchPlan* const plan = audio.settings.stretch) {
        return {.start = plan->start_tick,
                .end = plan->loop ? plan->loop_end_tick : plan->end_tick,
                .loops = plan->loop && plan->loop_end_tick > plan->loop_start_tick,
                .loop_begin = plan->loop_start_tick,
                .per_frame = by_tempo};
    }
    const double per_frame =
        static_cast<double>(ClipAutomation::ticks_per_second) * seconds_per_frame;
    return {.start = static_cast<double>(audio.settings.start) * per_frame,
            .end = static_cast<double>(audio.settings.end) * per_frame,
            .per_frame = per_frame,
            .per_place = per_frame,
            .by_frames = true};
}

double round_loop(double place, const Course& course) noexcept EVENFLOW_REALTIME
{
    const double early = course.per_frame * slack;
    if (!course.loops || place < course.end - early) {
        return place;
    }
    const double pass = course.end - course.loop_begin;
    return course.loop_begin
           + std::max(std::fmod(place - course.loop_begin + early, pass) - early, 0.0);
}

} // namespace

void ClipPlaces::nudge(const Into& into, double by) noexcept EVENFLOW_REALTIME
{
    nudged_ = Nudge{.ticks = into.ticks, .frames = into.frames, .by = by};
}

std::span<const ClipPart>
ClipPlaces::parts(const ClipPlayer& player, const TransportBlock& block,
                  std::span<const ClipNode> clips, std::size_t first, std::size_t frames,
                  double seconds_per_frame, std::span<ClipPart> into) noexcept EVENFLOW_REALTIME
{
    const std::span<const ClipPlayer::Change> changes = player.changes();
    const ClipNode* node = clip_ != ClipId{} ? find_clip(clips, clip_) : nullptr;
    Course course = node != nullptr ? course_of(*node, block, seconds_per_frame) : Course{};
    if (first == 0) {
        next_change_ = 0;
        const std::optional<ClipPlayer::Reached> reached = player.reached();
        if (!reached) {
            clip_ = {};
            node = nullptr;
        } else {
            const bool same = clip_ == reached->clip;
            clip_ = reached->clip;
            node = find_clip(clips, clip_);
            course = node != nullptr ? course_of(*node, block, seconds_per_frame) : Course{};
            const double place = reached->place * course.per_place;
            const double apart = std::abs(place - place_);
            const double near =
                course.per_frame > 0.0 ? most_apart / seconds_per_frame * course.per_frame
                                       : std::numeric_limits<double>::infinity();
            const bool round =
                course.loops && std::abs(course.end - course.loop_begin - apart) <= near;
            if (!same || (apart > near && !round)) {
                since_ += same ? place - place_ : place - course.start - since_;
                place_ = place;
                over_ = false;
            }
        }
        if (nudged_ && node != nullptr) {
            const double far = course.far_in(nudged_->ticks, nudged_->frames);
            since_ += nudged_->by * course.per_place;
            if (since_ < 0.0) {
                since_ = far;
            }
            place_ = round_loop(course.start + far, course);
            over_ = false;
        }
        nudged_.reset();
    }
    std::size_t count = 0;
    const auto put = [&](const ClipPart& part) noexcept EVENFLOW_REALTIME {
        if (part.frames > 0 && count < into.size()) {
            into[count++] = part;
        }
    };
    // So many frames on.
    const auto go = [&](std::size_t by) noexcept EVENFLOW_REALTIME {
        if (node == nullptr || over_ || clip_ == ClipId{}) {
            put({.frames = by});
            return;
        }
        std::size_t sounds = by;
        if (!course.loops && course.per_frame > 0.0) {
            const double left =
                std::max(std::ceil((course.end - place_) / course.per_frame - slack), 0.0);
            if (left <= static_cast<double>(by)) {
                sounds = static_cast<std::size_t>(left);
                over_ = true;
            }
        }
        put({.frames = sounds,
             .clip = clip_,
             .place = place_,
             .since = since_,
             .per_frame = course.per_frame,
             .loops = course.loops,
             .loop_begin = course.loop_begin,
             .loop_end = course.end});
        put({.frames = by - sounds});
        const double on = static_cast<double>(sounds) * course.per_frame;
        since_ += on;
        place_ = round_loop(place_ + on, course);
    };
    std::size_t at = first;
    const std::size_t end = first + frames;
    for (; next_change_ < changes.size() && changes[next_change_].frame < end; ++next_change_) {
        const ClipPlayer::Change& change = changes[next_change_];
        const std::size_t frame = std::max<std::size_t>(change.frame, at);
        go(frame - at);
        at = frame;
        clip_ = change.starts ? change.clip : ClipId{};
        node = change.starts ? find_clip(clips, clip_) : nullptr;
        if (node == nullptr) {
            continue;
        }
        course = course_of(*node, block, seconds_per_frame);
        since_ = course.far_in(change.into.ticks, change.into.frames);
        if (course.notes) {
            // They go by the tick, which comes between two frames.
            const TickPosition now =
                block.rate().advance(block.start(), static_cast<std::int64_t>(frame));
            since_ += static_cast<double>(now.tick - change.tick)
                      + static_cast<double>(now.fraction)
                            / static_cast<double>(block.rate().fraction_denominator());
        }
        place_ = round_loop(course.start + since_, course);
        over_ = false;
    }
    go(end - at);
    return into.first(count);
}

} // namespace evenflow::engine
