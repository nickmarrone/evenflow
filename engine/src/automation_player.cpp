// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/automation_player.hpp>
#include <evenflow/engine/lfo.hpp>

#include <cmath>
#include <utility>

namespace evenflow::engine {

namespace {

// Of a frame: less than any two moments that differ are apart, and more than the arithmetic
// is wrong by.
constexpr double slack = 1.0e-9;
// A clip's place is added up block by block.
constexpr double clip_slack = 1.0e-6;

} // namespace

AutomationPlayer::AutomationPlayer(const std::vector<OfClip>& clips, const DestinationRange& range)
    : of_clips_(true), smoothed_(range.smoothed), counts_(false), next_counts_(false)
{
    curves_.reserve(clips.size());
    for (const OfClip& each : clips) {
        Curve& curve = curves_.emplace_back(Curve{.given = each, .points = {}});
        curve.points.reserve(each.points->size());
        for (const AutomationPoint& point : *each.points) {
            curve.points.push_back(
                {.tick = point.tick,
                 .travel = std::clamp(range.travel_of_setting(point.value), 0.0, 1.0),
                 .curve = point.curve,
                 .hold = point.hold || range.steps > 1});
        }
    }
}

AutomationPlayer::AutomationPlayer(std::shared_ptr<const AutomationPoints> points,
                                   const DestinationRange& range)
    : AutomationPlayer(std::vector<OfClip>{{.points = std::move(points)}}, range)
{
    of_clips_ = false;
    counts_ = true;
    next_counts_ = true;
}

void AutomationPlayer::reserve(std::size_t lateness, std::size_t frames)
{
    if (moments_.size() < lateness + frames) {
        moments_.assign(lateness + frames, Moment{});
        position_ = 0;
        known_ = 0;
        stands_ = 0;
    }
}

void AutomationPlayer::put(const Moment& moment) noexcept EVENFLOW_REALTIME
{
    const Moment before = known_ > 0 ? ago(1) : Moment{};
    const bool same = known_ > 0 && !moment.jumps && moment.travel == before.travel
                      && moment.counts == before.counts;
    stands_ = same ? std::min(stands_ + 1, moments_.size()) : 1;
    moments_[position_] = moment;
    position_ = position_ + 1 == moments_.size() ? 0 : position_ + 1;
    known_ = std::min(known_ + 1, moments_.size());
}

double AutomationPlayer::leap_to(std::size_t index) const noexcept EVENFLOW_REALTIME
{
    if (index == 0) {
        return 0.0;
    }
    const Point& from = points()[index - 1];
    const Point& to = points()[index];
    // A line ends where the point is.
    return from.hold || from.tick == to.tick ? to.travel - from.travel : 0.0;
}

double AutomationPlayer::travel_at(const Stretch& stretch, double into) const noexcept
    EVENFLOW_REALTIME
{
    const std::vector<Point>& all = points();
    if (next_ == 0) {
        return all.front().travel;
    }
    const Point& from = all[next_ - 1];
    if (next_ == all.size() || from.hold) {
        return from.travel;
    }
    const double after = static_cast<double>(stretch.tick - from.tick) + into;
    // The first sample at or after the point has the point's value.
    if (after < stretch.per_frame - stretch.slack) {
        return from.travel;
    }
    const Point& to = all[next_];
    const double part = std::min(after / static_cast<double>(to.tick - from.tick), 1.0);
    return from.travel
           + (from.curve == 0.0 ? part : bent(part, from.curve)) * (to.travel - from.travel);
}

void AutomationPlayer::run(std::size_t frames, const ModulationTime& time,
                           std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    const Stretch stretch{.frames = frames,
                          .tick = time.tick,
                          .into_tick = time.into_tick,
                          .per_frame = time.ticks_per_frame,
                          .slack = time.ticks_per_frame * slack,
                          .moves = time.playing};
    counts_ = change_ ? !next_counts_ : next_counts_;
    run_along(0, stretch, ramp_frames);
    counts_ = next_counts_;
    change_.reset();
}

void AutomationPlayer::run(std::size_t frames, std::span<const ClipPart> parts,
                           std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    std::size_t done = 0;
    for (const ClipPart& part : parts) {
        std::size_t left = std::min(part.frames, frames - done);
        done += left;
        std::size_t curve = 0;
        while (curve < curves_.size() && curves_[curve].given.clip != part.clip) {
            ++curve;
        }
        if (curve == curves_.size()) {
            rest(left);
            continue;
        }
        const std::optional<Tick>& own = curves_[curve].given.length;
        const bool goes_round = own || (part.loops && part.loop_end > part.loop_begin);
        const double first = own ? 0.0 : part.loop_begin;
        const double last = own ? static_cast<double>(*own) : part.loop_end;
        const double early = part.per_frame * clip_slack;
        double at = own ? part.since : part.place;
        if (own && at < 0.0) { // before the clip's own start
            at += last * std::ceil(-at / last);
        }
        while (left > 0) {
            std::size_t count = left;
            if (goes_round) {
                if (at >= last - early) {
                    at = first + std::max(std::fmod(at - first + early, last - first) - early, 0.0);
                }
                if (part.per_frame > 0.0) {
                    const double until = std::ceil((last - at) / part.per_frame - clip_slack);
                    if (until < static_cast<double>(left)) {
                        count = std::max<std::size_t>(static_cast<std::size_t>(until), 1);
                    }
                }
            }
            const double whole = std::floor(at);
            run_along(curve,
                      {.frames = count,
                       .tick = static_cast<Tick>(whole),
                       .into_tick = at - whole,
                       .per_frame = part.per_frame,
                       .slack = early},
                      ramp_frames);
            at += static_cast<double>(count) * part.per_frame;
            left -= count;
        }
    }
    if (done < frames) {
        const Moment now = known_ > 0 ? ago(1) : Moment{.counts = false};
        for (; done < frames; ++done) {
            put({.travel = now.travel, .counts = now.counts});
        }
    }
}

void AutomationPlayer::rest(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    const Moment before = known_ > 0 ? ago(1) : Moment{.counts = false};
    for (std::size_t n = 0; n < frames; ++n) {
        put({.travel = before.travel,
             .counts = false,
             .jumps = n == 0 && before.counts && !smoothed_});
    }
    rested_ = std::min(rested_ + frames, std::numeric_limits<std::size_t>::max() / 2);
    counts_ = false;
    tick_.reset();
}

void AutomationPlayer::run_along(std::size_t curve, const Stretch& stretch,
                                 std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    const bool goes_on = curve == curve_ && tick_
                         && std::abs(static_cast<double>(stretch.tick - *tick_)
                                     + (stretch.into_tick - into_tick_))
                                < 0.5 * stretch.per_frame;
    curve_ = curve;
    const std::vector<Point>& all = points();
    const double per_frame = stretch.moves ? stretch.per_frame : 0.0;
    // How far the point is from the start of the run, in ticks.
    const auto away = [&stretch](const Point& point) noexcept EVENFLOW_REALTIME {
        return static_cast<double>(point.tick - stretch.tick) - stretch.into_tick;
    };
    std::optional<double> before;
    bool starts = false;
    if (!goes_on) {
        next_ = static_cast<std::size_t>(
            std::partition_point(all.begin(), all.end(),
                                 [&](const Point& point) noexcept EVENFLOW_REALTIME {
                                     return away(point) <= stretch.slack;
                                 })
            - all.begin());
        if (of_clips_ && !counts_) {
            starts = !smoothed_;
            // Nothing is heard any more of where it was, or something still is.
            if (rested_ < ramp_frames && known_ > 0) {
                before = ago(1).travel;
            } else {
                leaving_ = {};
            }
        } else if (known_ > 0) {
            before = ago(1).travel;
        }
    }
    if (of_clips_) {
        counts_ = true;
        rested_ = 0;
    }
    for (std::size_t n = 0; n < stretch.frames; ++n) {
        const double into = static_cast<double>(n) * per_frame;
        double leap = 0.0;
        bool jumps = std::exchange(starts, false);
        while (next_ < all.size() && away(all[next_]) <= into + stretch.slack) {
            leap += leap_to(next_);
            ++next_;
        }
        double travel = travel_at(stretch, stretch.into_tick + into);
        if (before) {
            // Somewhere else in time, or on other points: from where it was.
            leap = travel - *before;
            leaving_ = {};
            before.reset();
        }
        if (leap != 0.0) {
            jumps = true;
            if (smoothed_) {
                const double left = leaving_.value() - leap;
                leaving_ = {};
                leaving_.set_target(left, 0);
                leaving_.set_target(0.0, ramp_frames);
            }
        }
        if (!leaving_.settled()) {
            travel += leaving_.next();
        }
        if (change_ && n == *change_) {
            counts_ = next_counts_;
        }
        put({.travel = travel, .counts = counts_, .jumps = jumps});
    }
    const double end = stretch.into_tick + static_cast<double>(stretch.frames) * per_frame;
    const double whole = std::floor(end);
    tick_ = stretch.tick + static_cast<Tick>(whole);
    into_tick_ = end - whole;
}

void AutomationPlayer::take_over_from(const AutomationPlayer& previous) noexcept
    EVENFLOW_REALTIME
{
    // As much as both hold.
    known_ = std::min(previous.known_, moments_.size());
    position_ = known_ == moments_.size() ? 0 : known_;
    for (std::size_t n = 0; n < known_; ++n) {
        moments_[n] = previous.ago(known_ - n);
    }
    stands_ = std::min(previous.stands_, known_);
    counts_ = previous.counts_;
    next_counts_ = previous.next_counts_;
    leaving_ = previous.leaving_;
    rested_ = previous.rested_;
    tick_.reset();
    if (smoothed_ != previous.smoothed_) {
        return;
    }
    const Curve& before = previous.curves_[previous.curve_];
    for (std::size_t n = 0; n < curves_.size(); ++n) {
        const OfClip& given = curves_[n].given;
        if (given.points == before.given.points && given.clip == before.given.clip
            && curves_[n].points.size() == before.points.size()) {
            curve_ = n;
            next_ = previous.next_;
            tick_ = previous.tick_;
            into_tick_ = previous.into_tick_;
            return;
        }
    }
}

} // namespace evenflow::engine
