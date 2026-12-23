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

} // namespace

AutomationPlayer::AutomationPlayer(std::shared_ptr<const AutomationPoints> points,
                                   const DestinationRange& range)
    : given_(std::move(points)), smoothed_(range.smoothed)
{
    points_.reserve(given_->size());
    for (const AutomationPoint& point : *given_) {
        points_.push_back({.tick = point.tick,
                           .travel = std::clamp(range.travel_of_setting(point.value), 0.0, 1.0),
                           .curve = point.curve,
                           .hold = point.hold || range.steps > 1});
    }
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
    const Point& from = points_[index - 1];
    const Point& to = points_[index];
    // A line ends where the point is.
    return from.hold || from.tick == to.tick ? to.travel - from.travel : 0.0;
}

double AutomationPlayer::travel_at(const ModulationTime& time, double into) const noexcept
    EVENFLOW_REALTIME
{
    if (next_ == 0) {
        return points_.front().travel;
    }
    const Point& from = points_[next_ - 1];
    if (next_ == points_.size() || from.hold) {
        return from.travel;
    }
    const double after = static_cast<double>(time.tick - from.tick) + into;
    // The first sample at or after the point has the point's value.
    if (after < time.ticks_per_frame * (1.0 - slack)) {
        return from.travel;
    }
    const Point& to = points_[next_];
    const double part = std::min(after / static_cast<double>(to.tick - from.tick), 1.0);
    return from.travel
           + (from.curve == 0.0 ? part : bent(part, from.curve)) * (to.travel - from.travel);
}

void AutomationPlayer::run(std::size_t frames, const ModulationTime& time,
                           std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    const double per_frame = time.playing ? time.ticks_per_frame : 0.0;
    const double early = time.ticks_per_frame * slack;
    // How far the point is from the start of the run, in ticks.
    const auto away = [&time](const Point& point) noexcept EVENFLOW_REALTIME {
        return static_cast<double>(point.tick - time.tick) - time.into_tick;
    };
    const bool goes_on = tick_
                         && std::abs(static_cast<double>(time.tick - *tick_)
                                     + (time.into_tick - into_tick_))
                                < 0.5 * time.ticks_per_frame;
    std::optional<double> before;
    if (!goes_on) {
        next_ = static_cast<std::size_t>(
            std::partition_point(points_.begin(), points_.end(),
                                 [&](const Point& point) noexcept EVENFLOW_REALTIME {
                                     return away(point) <= early;
                                 })
            - points_.begin());
        if (known_ > 0) {
            before = ago(1).travel;
        }
    }
    if (change_) {
        counts_ = !next_counts_;
    } else {
        counts_ = next_counts_;
    }
    for (std::size_t n = 0; n < frames; ++n) {
        const double into = static_cast<double>(n) * per_frame;
        double leap = 0.0;
        bool jumps = false;
        while (next_ < points_.size() && away(points_[next_]) <= into + early) {
            leap += leap_to(next_);
            ++next_;
        }
        double travel = travel_at(time, time.into_tick + into);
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
    counts_ = next_counts_;
    change_.reset();
    const double end = time.into_tick + static_cast<double>(frames) * per_frame;
    const double whole = std::floor(end);
    tick_ = time.tick + static_cast<Tick>(whole);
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
    if (given_ == previous.given_ && smoothed_ == previous.smoothed_
        && points_.size() == previous.points_.size()) {
        next_ = previous.next_;
        tick_ = previous.tick_;
        into_tick_ = previous.into_tick_;
    }
}

} // namespace evenflow::engine
