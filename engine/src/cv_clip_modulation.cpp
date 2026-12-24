// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_clip_modulation.hpp>

#include <evenflow/engine/cv_level.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace evenflow::engine {

namespace {

constexpr std::array<CvInputPort, CvClipModulation::inputs> ports_in{
    CvInputPort{.kind = CvInputKind::control}, CvInputPort{.kind = CvInputKind::control}};

// Of a frame: more than the arithmetic is wrong by.
constexpr double slack = 1.0e-6;
// A track's place is added up block by block: that much of a frame apart is still the same.
constexpr double same_place = 0.01;

constexpr double nowhere = std::numeric_limits<double>::infinity();

} // namespace

CvClipModulation::CvClipModulation(const std::vector<AutomationPlayer::OfClip>& clips,
                                   CvRange range)
    : range_(range)
{
    curves_.reserve(clips.size());
    for (const AutomationPlayer::OfClip& clip : clips) {
        if (!clip.points || clip.points->empty()) {
            continue;
        }
        Curve& curve = curves_.emplace_back(
            Curve{.clip = clip.clip,
                  .length = clip.length ? static_cast<double>(*clip.length) : 0.0});
        curve.points.reserve(clip.points->size());
        for (const AutomationPoint& point : *clip.points) {
            const double travel =
                std::clamp(ClipCurve::range.travel_of_setting(point.value), 0.0, 1.0);
            curve.points.push_back({.tick = static_cast<double>(point.tick),
                                    .value = 2.0 * travel - 1.0,
                                    .curve = point.curve,
                                    .hold = point.hold});
        }
    }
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
    return {.inputs = ports_in, .outputs = {&range_, 1}};
}

void CvClipModulation::prepare(double sample_rate, std::size_t max_frames)
{
    trail_.prepare(sample_rate);
    // A part is a frame at least.
    coming_.assign(max_frames + 1, {});
}

const CvClipModulation::Curve* CvClipModulation::curve_of(ClipId clip) const noexcept
    EVENFLOW_REALTIME
{
    for (const Curve& curve : curves_) {
        if (curve.clip == clip && clip != ClipId{}) {
            return &curve;
        }
    }
    return nullptr;
}

CvClipModulation::Place CvClipModulation::place_at(const Curve& curve, const Part& part,
                                                   std::int64_t frame) noexcept EVENFLOW_REALTIME
{
    const ClipPart& clip = part.part;
    const bool own = curve.length > 0.0;
    const double begin = own ? 0.0 : clip.loop_begin;
    const double end = own                                                ? curve.length
                       : clip.loops && clip.loop_end > clip.loop_begin ? clip.loop_end
                                                                           : nowhere;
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

bool CvClipModulation::goes_on(const Part& part, const Part& next) const noexcept EVENFLOW_REALTIME
{
    const Curve* const curve = curve_of(next.part.clip);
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

void CvClipModulation::play(std::span<const ClipPart> parts, std::int64_t now) noexcept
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

std::int64_t CvClipModulation::wakes_at() const noexcept EVENFLOW_REALTIME
{
    return next_ < count_ ? coming_[next_].frame : never;
}

void CvClipModulation::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    trail_.move(stretch.elapsed());
    bool another = edited_;
    edited_ = false;
    for (; next_ < count_ && coming_[next_].frame <= stretch.frame(); ++next_) {
        now_ = coming_[next_];
        another = true;
    }

    double from = 0.0;
    double to = 0.0;
    trail_.cut(stretch);
    if (const Curve* const curve = curve_of(now_.part.clip)) {
        const Place place = place_at(*curve, now_, stretch.frame());
        const std::vector<Point>& all = curve->points;
        const auto next = std::upper_bound(all.begin(), all.end(), place.tick,
                                           [](double tick, const Point& point) noexcept
                                               EVENFLOW_REALTIME { return tick < point.tick; });
        const auto value = [&](double tick) noexcept EVENFLOW_REALTIME {
            if (next == all.begin()) {
                return next->value;
            }
            const Point& before = *(next - 1);
            if (next == all.end() || before.hold) {
                return before.value;
            }
            const double part = (tick - before.tick) / (next->tick - before.tick);
            return before.value + bent(part, before.curve) * (next->value - before.value);
        };
        // To the next point, or to where it goes round.
        const double corner =
            std::min(place.end, next == all.end() ? nowhere : next->tick) - place.tick;
        const double pace = now_.part.per_frame;
        CvCycle::cut_at(stretch, corner, pace);
        from = value(place.tick);
        to = value(place.tick + CvCycle::way(stretch, corner, pace));
    }
    // From one curve to another, or to none, in a few milliseconds (CLM-3).
    if (another && std::abs(trail_.now() - from) > 1.0e-6) {
        trail_.leave(from);
        trail_.cut(stretch);
    }
    const CvTrail::Ends ends = trail_.plan(stretch.length(), from, to);
    const CvReading by = stretch.in(level);
    const CvReading shift = stretch.in(bias);
    stretch.out(0, cv_levelled(ends.from, by.from, shift.from, range_),
                cv_levelled(ends.to, by.to, shift.to, range_));
}

void CvClipModulation::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvClipModulation&>(previous);
    now_ = was.now_;
    trail_ = was.trail_;
    edited_ = true;
}

} // namespace evenflow::engine
