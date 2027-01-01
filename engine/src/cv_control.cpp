// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_control.hpp>

#include <evenflow/engine/lfo.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <utility>

namespace evenflow::engine {

namespace {

constexpr std::array<CvInputPort, CvShape::inputs> shape_in{};
constexpr CvRange shape_range{.low = -1.0, .high = 1.0};
constexpr std::array<CvRange, CvControl::outputs> travel{CvRange{.low = 0.0, .high = 1.0},
                                                         CvRange{.low = 0.0, .high = 1.0}};

// How long a change takes that would click.
constexpr double glide_seconds = 0.005;
// Of the travel: beyond its ends by no more than this is rounding.
constexpr double slack = 1.0e-9;

} // namespace

// CvShape

CvPorts CvShape::ports() const noexcept
{
    return {.inputs = shape_in, .outputs = {&shape_range, 1}};
}

double CvShape::shaped(double volts, double bend, double one_way_by) const noexcept
    EVENFLOW_REALTIME
{
    // A voltage beyond the range moves it further (TOOL-44).
    double part = 0.0;
    if (source_.unipolar()) {
        part = (volts - source_.low) / (source_.high - source_.low);
    } else {
        part = volts / source_.high;
        part += one_way_by * (0.5 * (part + 1.0) - part);
    }
    return bend == 0.0 || std::abs(part) >= 1.0 ? part : bent(part, bend);
}

void CvShape::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const CvReading in = stretch.in(signal);
    const CvReading bend = stretch.in(curve);
    const CvReading way = stretch.in(one_way);
    stretch.out(0, shaped(in.from, bend.from, way.from), shaped(in.to, bend.to, way.to));
    stretch.rest();
    if (bend.from == 0.0 && bend.to == 0.0 && stretch.sums()) {
        const double add = shaped(0.0, 0.0, way.from);
        stretch.add(0, add);
        stretch.gain(0, signal, shaped(1.0, 0.0, way.from) - add);
    }
}

// CvControl

CvControl::CvControl(Kind kind) : kind_(kind)
{
    // What lies on top of the Base Value comes in and changes over by itself, in run().
    ports_.fill({.kind = CvInputKind::choice});
    ports_[base].kind = kind == Kind::smooth ? CvInputKind::control : CvInputKind::choice;
    for (const std::size_t n : {lane_on, clips_on, range_on}) {
        ports_[n].kind = CvInputKind::gate;
    }
    for (const std::size_t n : {minimum, maximum}) {
        ports_[n].kind = CvInputKind::place; // a Range may go beyond the travel
    }
    ports_[offsets].kind = CvInputKind::voltage;
}

CvPorts CvControl::ports() const noexcept
{
    return {.inputs = ports_, .outputs = travel};
}

void CvControl::prepare(double sample_rate, std::size_t /*max_frames*/)
{
    glide_ = std::max<std::int64_t>(1, std::llround(glide_seconds * sample_rate));
    for (Layer& layer : layers_) {
        layer.at.prepare(sample_rate);
    }
}

void CvControl::take_over(double at) noexcept EVENFLOW_REALTIME
{
    holds_ = true;
    handled_ = true;
    hand_to_ = std::clamp(at, 0.0, 1.0);
}

void CvControl::take_over(double at, std::int64_t after) noexcept EVENFLOW_REALTIME
{
    const Move move{.at = std::max<std::int64_t>(0, after), .to = std::clamp(at, 0.0, 1.0)};
    if (moves_count_ == moves_.size()) {
        moves_.back() = move;
    } else {
        moves_[moves_count_++] = move;
    }
    moves_new_ = true;
}

void CvControl::release(std::int64_t frames) noexcept EVENFLOW_REALTIME
{
    if (held()) {
        moves_count_ = 0;
        moves_new_ = false;
        holds_ = false;
        handled_ = true;
        release_ = frames;
    }
}

void CvControl::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const std::int64_t elapsed = stretch.elapsed();
    const bool jumps = kind_ != Kind::smooth;
    constexpr std::array<std::size_t, layers> on{lane_on, clips_on, range_on};
    // A new Range is gone over to, except by what only has steps.
    const auto goes_at_once = [&](std::size_t part) noexcept EVENFLOW_REALTIME {
        return part == of_range ? kind_ == Kind::steps : jumps;
    };
    // A control that is there from the start is where it belongs at once.
    const bool at_once = !started_ && !joins_;
    presence_.move(elapsed);
    presence_.go(1.0, at_once ? 0 : glide_);
    presence_.cut(stretch);
    for (std::size_t n = 0; n < layers; ++n) {
        Layer& layer = layers_[n];
        layer.share.move(elapsed);
        layer.at.move(elapsed);
        layer.share.go(stretch.in(on[n]).on ? 1.0 : 0.0, at_once || goes_at_once(n) ? 0 : glide_);
        layer.share.cut(stretch);
        layer.at.cut(stretch);
    }
    driven_.move(elapsed);
    hand_.move(elapsed);
    hand_at_.move(elapsed);
    if (std::exchange(moves_new_, false)) {
        for (Move& move : std::span(moves_).first(moves_count_)) {
            if (std::exchange(move.added, false)) {
                move.at += stretch.frame();
            }
        }
    }
    std::size_t due = 0;
    while (due < moves_count_ && moves_[due].at <= stretch.frame()) {
        holds_ = true;
        handled_ = true;
        hand_to_ = moves_[due].to;
        ++due;
    }
    if (due != 0) {
        std::shift_left(moves_.begin(), moves_.begin() + static_cast<std::ptrdiff_t>(moves_count_),
                        static_cast<std::ptrdiff_t>(due));
        moves_count_ -= due;
    }
    if (moves_count_ != 0) {
        stretch.cut(moves_[0].at - stretch.frame());
    }
    if (handled_) {
        handled_ = false;
        if (holds_) {
            if (hand_.value == 0.0 || hand_.target == 0.0) {
                // From where it is.
                hand_at_ = {.value = driven_.now(), .target = driven_.now()};
                hand_ = {.value = 1.0, .target = 1.0};
            }
            hand_at_.go(hand_to_, jumps ? 0 : glide_);
        } else {
            hand_.go(0.0, kind_ == Kind::steps ? 0 : release_);
        }
    }
    hand_at_.cut(stretch);
    hand_.cut(stretch);
    started_ = true;
    joins_ = false;

    // Nothing cuts the stretch from here on.
    const bool edited = std::exchange(edited_, false);
    if (edited) {
        stretch.cut(glide_); // what is left of a change goes in one line at most
    }
    const auto there = [](const CvRamp& ramp) noexcept EVENFLOW_REALTIME { return ramp.left == 0; };
    const bool settled =
        moves_count_ == 0 && there(presence_) && there(hand_)
        && std::ranges::all_of(layers_, [&](const Layer& layer) noexcept EVENFLOW_REALTIME {
               return there(layer.share) && layer.at.settled()
                      && layer.off == (layer.share.target == 0.0);
           });
    // It is then a sum of its inputs, but for the ends of a Range that move, and of where the
    // hand is, which goes there in one straight line.
    if (settled && !edited && stretch.stands(minimum) && stretch.stands(maximum)) {
        stretch.lengthen();
        hand_at_.cut(stretch);
    }
    const std::int64_t length = stretch.length();
    const CvReading own = stretch.in(base);
    CvTrail::Ends sum{.from = own.from, .to = own.to};
    const auto mix = [&](const CvRamp& share, double from, double to) noexcept EVENFLOW_REALTIME {
        sum.from += share.value * (from - sum.from);
        sum.to += share.after(length) * (to - sum.to);
    };
    const auto put = [&](Part part, double from, double to) noexcept EVENFLOW_REALTIME {
        Layer& layer = layers_[part];
        if (layer.share.target == 0.0) {
            layer.at.forget();
            from = to = layer.at.now();
        } else if ((edited || (layer.off && !at_once)) && layer.share.value > 0.0
                   && !goes_at_once(part) && std::abs(layer.at.now() - from) > slack) {
            layer.at.leave(from);
        }
        layer.off = layer.share.target == 0.0;
        const CvTrail::Ends ends = layer.at.plan(length, from, to);
        mix(layer.share, ends.from, ends.to);
    };
    put(of_lane, stretch.in(lane).from, stretch.in(lane).to);
    put(of_clips, stretch.in(clips).from, stretch.in(clips).to);
    const CvReading by = stretch.in(range);
    const CvReading low = stretch.in(minimum);
    const CvReading high = stretch.in(maximum);
    put(of_range, low.from + by.from * (high.from - low.from),
        low.to + by.to * (high.to - low.to));
    mix(hand_, hand_at_.value, hand_at_.after(length));
    (void)driven_.plan(length, sum.from, sum.to);
    stretch.out(base_value, sum.from, sum.to);

    const double sum_of_base = sum.from;
    const CvReading moved = stretch.in(offsets);
    sum.from += presence_.value * moved.from;
    sum.to += presence_.after(length) * moved.to;
    const auto beyond = [](double at) noexcept EVENFLOW_REALTIME {
        return at < -slack || at > 1.0 + slack;
    };
    // Where it comes to an end of its travel, or away from it, there is a corner.
    for (const double end : {0.0, 1.0}) {
        if ((sum.from < end) == (sum.to < end) || sum.from == end || sum.to == end) {
            continue;
        }
        const double way = (end - sum.from) / (sum.to - sum.from);
        const double frames = way * static_cast<double>(stretch.length());
        const bool leaves = end == 0.0 ? sum.to < end : sum.to > end;
        const auto corner = static_cast<std::int64_t>(leaves ? std::ceil(frames)
                                                             : std::floor(frames));
        const auto whole = static_cast<double>(stretch.length());
        stretch.cut(std::max<std::int64_t>(1, corner));
        sum.to = std::lerp(sum.from, sum.to, static_cast<double>(stretch.length()) / whole);
    }
    beyond_ = beyond(sum.from) || beyond(sum.to);
    clamped_ = clamped_ || beyond_;
    stretch.out(value, std::clamp(sum.from, 0.0, 1.0), std::clamp(sum.to, 0.0, 1.0));
    if (there(presence_) && there(hand_) && there(hand_at_)
        && std::ranges::all_of(layers_, [&](const Layer& layer) noexcept EVENFLOW_REALTIME {
               return there(layer.share) && layer.at.settled();
           })) {
        stretch.rest();
        if (!beyond_ && stretch.sums()) {
            stretch.add(base_value, sum_of_base);
            stretch.add(value, sum_of_base);
            stretch.gain(value, offsets, 1.0);
            stretch.within(value, 0.0, 1.0);
        }
    }
}

void CvControl::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvControl&>(previous);
    started_ = was.started_;
    joins_ = was.joins_;
    edited_ = true;
    layers_ = was.layers_;
    presence_ = was.presence_;
    // A call since then, to this one, counts more.
    if (moves_count_ == 0) {
        moves_ = was.moves_;
        moves_count_ = was.moves_count_;
        moves_new_ = was.moves_new_;
    }
    if (!handled_) {
        holds_ = was.holds_;
        handled_ = was.handled_;
        hand_to_ = was.hand_to_;
        release_ = was.release_;
    }
    hand_ = was.hand_;
    hand_at_ = was.hand_at_;
    driven_ = was.driven_;
    clamped_ = was.clamped_;
    beyond_ = was.beyond_;
}

} // namespace evenflow::engine
