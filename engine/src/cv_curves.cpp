// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_curves.hpp>

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/cv_level.hpp>
#include <evenflow/engine/lfo.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace evenflow::engine {

namespace {

constexpr std::array<CvInputPort, CvClipModulation::inputs> modulation_in{
    CvInputPort{.kind = CvInputKind::control}, CvInputPort{.kind = CvInputKind::control}};
constexpr std::array<CvRange, CvAutomation::outputs> automation_out{
    CvRange{.low = 0.0, .high = 1.0}, cv_unipolar};

// Of a frame: more than the arithmetic is wrong by.
constexpr double slack = 1.0e-6;
// A track's place is added up block by block: that much of a frame apart is still the same.
constexpr double same_place = 0.01;
// Of the travel: less than this is no jump.
constexpr double least_jump = 1.0e-6;

constexpr double nowhere = std::numeric_limits<double>::infinity();

// Lets a stretch that was planned to go from one end to the other end where nothing is left of
// a change.
void end_with(const CvTrail& change, CvStretch& stretch, CvTrail::Ends& ends) noexcept
    EVENFLOW_REALTIME
{
    const auto planned = static_cast<double>(stretch.length());
    change.cut(stretch);
    if (static_cast<double>(stretch.length()) < planned) {
        ends.to = ends.from
                  + (ends.to - ends.from) * static_cast<double>(stretch.length()) / planned;
    }
}

} // namespace

// CvCurve

CvCurve::CvCurve(const AutomationPoints& points, const DestinationRange& range)
{
    points_.reserve(points.size());
    for (const AutomationPoint& point : points) {
        points_.push_back({.tick = static_cast<double>(point.tick),
                           .travel = std::clamp(range.travel_of_setting(point.value), 0.0, 1.0),
                           .curve = point.curve,
                           .hold = point.hold || range.steps > 1});
    }
}

CvCurve::Read CvCurve::read(CvStretch& stretch, double tick, double pace, double end,
                            bool lengthens) const noexcept EVENFLOW_REALTIME
{
    const auto next = std::upper_bound(points_.begin(), points_.end(), tick,
                                       [](double at, const Point& point) noexcept
                                           EVENFLOW_REALTIME { return at < point.tick; });
    const auto value = [&](double at) noexcept EVENFLOW_REALTIME {
        if (next == points_.begin()) {
            return next->travel;
        }
        const Point& before = *(next - 1);
        if (next == points_.end() || before.hold) {
            return before.travel;
        }
        const double part = (at - before.tick) / (next->tick - before.tick);
        return before.travel + bent(part, before.curve) * (next->travel - before.travel);
    };
    if (lengthens
        && (next == points_.begin() || next == points_.end() || (next - 1)->hold
            || (next - 1)->curve == 0.0 || pace == 0.0)) {
        stretch.lengthen();
    }
    const double corner = std::min(end, next == points_.end() ? nowhere : next->tick) - tick;
    CvCycle::cut_at(stretch, corner, pace);
    // On the first frame at or after a point the value is the point's own (AUT-5), and on the
    // next one it is where the curve has got to.
    double from = value(tick);
    if (next != points_.begin() && (next - 1)->tick > tick - pace) {
        from = (next - 1)->travel;
        if (!(next - 1)->hold && next != points_.end()) {
            stretch.cut(1);
        }
    }
    Read read{.travel = {.from = from,
                         .to = value(tick + CvCycle::way(stretch, corner, pace))}};
    // The points gone past in the frame before: after one that holds, or on one tick with the
    // one before it, there is no way to it.
    for (auto point = next; point != points_.begin() && (point - 1)->tick > tick - pace; --point) {
        read.steps = read.steps
                     || (point - 1 != points_.begin()
                         && ((point - 2)->hold || (point - 2)->tick == (point - 1)->tick));
    }
    return read;
}

// CvClipCurves

CvClipCurves::CvClipCurves(const std::vector<CurveOfClip>& clips,
                           const DestinationRange& range)
{
    curves_.reserve(clips.size());
    for (const CurveOfClip& clip : clips) {
        if (clip.points && !clip.points->empty()) {
            curves_.push_back({.clip = clip.clip,
                               .length = clip.length ? static_cast<double>(*clip.length) : 0.0,
                               .curve = CvCurve(*clip.points, range)});
        }
    }
}

void CvClipCurves::prepare(std::size_t max_frames)
{
    // A part is a frame at least.
    coming_.assign(max_frames + 1, {});
}

const CvClipCurves::OfClip* CvClipCurves::curve_of(ClipId clip) const noexcept EVENFLOW_REALTIME
{
    for (const OfClip& curve : curves_) {
        if (curve.clip == clip && clip != ClipId{}) {
            return &curve;
        }
    }
    return nullptr;
}

CvClipCurves::Place CvClipCurves::place_at(const OfClip& curve, const Part& part,
                                           std::int64_t frame) noexcept EVENFLOW_REALTIME
{
    const ClipPart& clip = part.part;
    const bool own = curve.length > 0.0;
    const double begin = own ? 0.0 : clip.loop_begin;
    double end = nowhere;
    if (own) {
        end = curve.length;
    } else if (clip.loops && clip.loop_end > clip.loop_begin) {
        end = clip.loop_end;
    }
    // A little ahead, so that rounding never makes a point a frame late.
    double at = (own ? clip.since : clip.place)
                + (static_cast<double>(frame - part.frame) + slack) * clip.per_frame;
    if (own && at < 0.0) { // before the clip's own start
        at += end * std::ceil(-at / end);
    }
    if (at >= end) {
        at = begin + std::fmod(at - begin, end - begin);
    }
    return {.tick = at, .end = end};
}

bool CvClipCurves::goes_on(const Part& part, const Part& next) const noexcept EVENFLOW_REALTIME
{
    const OfClip* const curve = curve_of(next.part.clip);
    if (curve == nullptr) {
        return curve_of(part.part.clip) == nullptr;
    }
    const ClipPart& was = part.part;
    const ClipPart& is = next.part;
    if (was.clip != is.clip || was.per_frame != is.per_frame || was.loops != is.loops
        || was.loop_begin != is.loop_begin || was.loop_end != is.loop_end) {
        return false;
    }
    const Place there = place_at(*curve, part, next.frame);
    const Place here = place_at(*curve, next, next.frame);
    const double apart = std::abs(there.tick - here.tick);
    const double near = same_place * is.per_frame;
    const double round = here.end - (curve->length > 0.0 ? 0.0 : is.loop_begin);
    return apart <= near || std::abs(round - apart) <= near;
}

void CvClipCurves::play(std::span<const ClipPart> parts, std::int64_t now) noexcept
    EVENFLOW_REALTIME
{
    next_ = 0;
    count_ = 0;
    Part last = now_;
    Part next{.frame = now};
    const auto put = [&]() noexcept EVENFLOW_REALTIME {
        if (!goes_on(last, next) && count_ < coming_.size()) {
            coming_[count_++] = next;
            last = next;
        }
    };
    if (parts.empty()) {
        put();
    }
    for (const ClipPart& part : parts) {
        next.part = part;
        put();
        next.frame += static_cast<std::int64_t>(part.frames);
    }
}

std::int64_t CvClipCurves::wakes_at() const noexcept EVENFLOW_REALTIME
{
    return next_ < count_ ? coming_[next_].frame : CvModule::never;
}

CvClipCurves::Read CvClipCurves::read(CvStretch& stretch, bool lengthens) noexcept
    EVENFLOW_REALTIME
{
    Read read{.another = edited_};
    edited_ = false;
    for (; next_ < count_ && coming_[next_].frame <= stretch.frame(); ++next_) {
        now_ = coming_[next_];
        read.another = true;
    }
    if (const OfClip* const curve = curve_of(now_.part.clip)) {
        const Place place = place_at(*curve, now_, stretch.frame());
        const CvCurve::Read at =
            curve->curve.read(stretch, place.tick, now_.part.per_frame, place.end, lengthens);
        read.counts = true;
        read.steps = at.steps || place.tick < tick_;
        read.travel = at.travel;
        tick_ = place.tick;
    }
    return read;
}

void CvClipCurves::take_over_from(const CvClipCurves& previous) noexcept EVENFLOW_REALTIME
{
    now_ = previous.now_;
    tick_ = previous.tick_;
    edited_ = true;
}

// CvClipModulation

CvClipModulation::CvClipModulation(const std::vector<CurveOfClip>& clips,
                                   CvRange range)
    : curves_(clips, ClipCurve::range), range_(range)
{
}

std::vector<double> CvClipModulation::settings_of(double level_at, double bias_at)
{
    std::vector<double> all(inputs, 0.0);
    all[level] = level_at;
    all[bias] = 0.5 * (bias_at + 1.0);
    return all;
}

CvPorts CvClipModulation::ports() const noexcept
{
    return {.inputs = modulation_in, .outputs = {&range_, 1}};
}

void CvClipModulation::prepare(double sample_rate, std::size_t max_frames)
{
    trail_.prepare(sample_rate);
    curves_.prepare(max_frames);
}

void CvClipModulation::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    trail_.move(stretch.elapsed());
    trail_.cut(stretch);
    const CvClipCurves::Read read = curves_.read(stretch, false);
    const double from = read.counts ? 2.0 * read.travel.from - 1.0 : 0.0;
    const double to = read.counts ? 2.0 * read.travel.to - 1.0 : 0.0;
    // From one curve to another, or to none, in a few milliseconds (CLM-3).
    if (read.another && std::abs(trail_.now() - from) > least_jump) {
        trail_.leave(from);
    }
    const CvTrail::Ends ends = trail_.plan(stretch.length(), from, to);
    const CvReading by = stretch.in(level);
    const CvReading shift = stretch.in(bias);
    stretch.out(0, cv_levelled(ends.from, by.from, shift.from, range_,
                            CvMakes::both_ways),
                cv_levelled(ends.to, by.to, shift.to, range_,
                            CvMakes::both_ways));
}

void CvClipModulation::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvClipModulation&>(previous);
    curves_.take_over_from(was.curves_);
    trail_ = was.trail_;
}

// CvClipAutomation

CvClipAutomation::CvClipAutomation(const std::vector<CurveOfClip>& clips,
                                   const DestinationRange& range)
    : curves_(clips, range), smoothed_(range.smoothed)
{
}

CvPorts CvClipAutomation::ports() const noexcept
{
    return {.outputs = automation_out};
}

void CvClipAutomation::prepare(double sample_rate, std::size_t max_frames)
{
    trail_.prepare(sample_rate);
    curves_.prepare(max_frames);
}

void CvClipAutomation::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    trail_.move(stretch.elapsed());
    trail_.cut(stretch);
    CvClipCurves::Read read = curves_.read(stretch, true);
    const double now = trail_.now();
    if (!read.counts) {
        stretch.lengthen();
        trail_.forget();
        (void)trail_.plan(stretch.length(), now, now);
        stretch.out(CvAutomation::travel, now);
        stretch.out(CvAutomation::on, 0.0);
        counts_ = false;
        return;
    }
    // The control goes over to it as it starts to count; from then on it does so here, where
    // the curve steps too.
    if (!smoothed_ || !counts_) {
        trail_.forget();
    } else if ((read.another || read.steps) && std::abs(now - read.travel.from) > least_jump) {
        trail_.leave(read.travel.from);
    }
    end_with(trail_, stretch, read.travel);
    counts_ = true;
    const CvTrail::Ends ends = trail_.plan(stretch.length(), read.travel.from, read.travel.to);
    stretch.out(CvAutomation::travel, ends.from, ends.to);
    stretch.out(CvAutomation::on, cv_gate_volts);
}

void CvClipAutomation::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvClipAutomation&>(previous);
    curves_.take_over_from(was.curves_);
    trail_ = was.trail_;
    counts_ = was.counts_;
}

// CvLane

CvLane::CvLane(const AutomationPoints& points, const DestinationRange& range)
    : curve_(points, range), smoothed_(range.smoothed)
{
}

void CvLane::set_counts(bool counts, std::int64_t from) noexcept EVENFLOW_REALTIME
{
    next_counts_ = counts;
    change_ = from;
}

CvPorts CvLane::ports() const noexcept
{
    return {.outputs = automation_out};
}

void CvLane::prepare(double sample_rate, std::size_t /*max_frames*/)
{
    trail_.prepare(sample_rate);
}

void CvLane::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    trail_.move(stretch.elapsed());
    trail_.cut(stretch);
    if (wakes_at() <= stretch.frame()) {
        counts_ = next_counts_;
    }
    const ModulationTime& time = stretch.time();
    const double pace = time.playing ? time.ticks_per_frame : 0.0;
    CvTrail::Ends ends{};
    if (!curve_.empty()) {
        const double tick = static_cast<double>(time.tick) + time.into_tick
                            + slack * time.ticks_per_frame;
        const CvCurve::Read at = curve_.read(stretch, tick, pace, nowhere, true);
        const double gone = tick - (tick_ + pace_ * static_cast<double>(stretch.elapsed()));
        const bool moved = edited_ || std::abs(gone) > 0.5 * time.ticks_per_frame;
        tick_ = tick;
        pace_ = pace;
        edited_ = false;
        ends = at.travel;
        // A jump of a value that is smoothed goes over in a few milliseconds (AUT-5): from
        // one step to another, to another place in the song, or to other points.
        if (!smoothed_ || !started_) {
            trail_.forget();
        } else if ((at.steps || moved) && std::abs(trail_.now() - ends.from) > least_jump) {
            trail_.leave(ends.from);
        }
        end_with(trail_, stretch, ends);
        ends = trail_.plan(stretch.length(), ends.from, ends.to);
    }
    started_ = true;
    stretch.out(CvAutomation::travel, ends.from, ends.to);
    stretch.out(CvAutomation::on, counts_ ? cv_gate_volts : 0.0);
}

void CvLane::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvLane&>(previous);
    started_ = was.started_;
    counts_ = was.counts_;
    next_counts_ = was.next_counts_;
    change_ = was.change_;
    tick_ = was.tick_;
    pace_ = was.pace_;
    edited_ = true;
    trail_ = was.trail_;
}

} // namespace evenflow::engine
