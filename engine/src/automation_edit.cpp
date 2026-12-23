// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/automation_edit.hpp>

#include <evenflow/engine/lfo.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <utility>
#include <vector>

namespace evenflow::engine {
namespace {

// A point of what is being put together. One that was `made` at a cut goes again where it
// changes nothing.
struct Piece {
    AutomationPoint point;
    bool made = false;
};
using Pieces = std::vector<Piece>;

double travel_of(const AutomationPoint& point, const DestinationRange& range)
{
    return std::clamp(range.travel_of_setting(point.value), 0.0, 1.0);
}

// A bent line is x / W(x) with W(x) = w (1 - x) + x, a projective map of [0, 1] to itself, and
// each part of one is another: its w is the ratio of W at its two ends.
double weight_of(double curve)
{
    return 1.0 / (0.5 + 0.4 * curve) - 1.0;
}

double curve_of_part(double curve, double from, double to)
{
    if (curve == 0.0) {
        return 0.0; // exactly
    }
    const double w = weight_of(curve);
    const auto weight_at = [w](double x) { return w * (1.0 - x) + x; };
    const double part = weight_at(from) / weight_at(to);
    return std::clamp((1.0 / (part + 1.0) - 0.5) / 0.4, AutomationPoint::min_curve,
                      AutomationPoint::max_curve);
}

double place_in(const AutomationPoint& from, const AutomationPoint& to, Tick tick)
{
    return static_cast<double>(tick - from.tick) / static_cast<double>(to.tick - from.tick);
}

// The value comes along a line that goes on past `tick`, or ends there.
bool on_line(const AutomationPoints& points, const DestinationRange& range, std::size_t next)
{
    return next > 0 && next < points.size() && !holds_after(points[next - 1], range);
}

// All before `tick`, and a point there for what the value comes to, if a line does.
Pieces before(const AutomationPoints& points, const DestinationRange& range, Tick tick)
{
    Pieces pieces;
    const auto after = std::ranges::lower_bound(points, tick, {}, &AutomationPoint::tick);
    const auto next = static_cast<std::size_t>(after - points.begin());
    for (std::size_t n = 0; n < next; ++n) {
        pieces.push_back({points[n]});
    }
    if (points.empty()) {
        return pieces;
    }
    AutomationPoint end{.tick = tick};
    if (next == 0) {
        end.value = points.front().value;
    } else if (next == points.size()) {
        end.value = points.back().value;
    } else if (!on_line(points, range, next)) {
        return pieces; // it holds
    } else if (points[next].tick == tick) {
        end.value = points[next].value;
    } else {
        const double part = place_in(points[next - 1], points[next], tick);
        end.value = range.setting_at(travel_at(points, range, tick));
        pieces.back().point.curve = curve_of_part(points[next - 1].curve, 0.0, part);
    }
    pieces.push_back({end, true});
    return pieces;
}

// A point at `tick` for what the value goes on from, and all after it.
Pieces from_on(const AutomationPoints& points, const DestinationRange& range, Tick tick)
{
    Pieces pieces;
    if (points.empty()) {
        return pieces;
    }
    const auto after = std::ranges::upper_bound(points, tick, {}, &AutomationPoint::tick);
    const auto next = static_cast<std::size_t>(after - points.begin());
    if (next == 0) {
        pieces.push_back({{.tick = tick, .value = points.front().value}, true});
    } else if (points[next - 1].tick == tick) {
        pieces.push_back({points[next - 1]});
    } else {
        AutomationPoint start = points[next - 1];
        start.tick = tick;
        if (on_line(points, range, next)) {
            const double part = place_in(points[next - 1], points[next], tick);
            start.value = range.setting_at(travel_at(points, range, tick));
            start.curve = curve_of_part(start.curve, part, 1.0);
        }
        pieces.push_back({start, true});
    }
    for (auto point = after; point != points.end(); ++point) {
        pieces.push_back({*point});
    }
    return pieces;
}

void move(Pieces& pieces, Tick by)
{
    for (Piece& piece : pieces) {
        piece.point.tick += by;
    }
}

bool changes_nothing(const Pieces& pieces, std::size_t n, const DestinationRange& range)
{
    const AutomationPoint& point = pieces[n].point;
    const AutomationPoint* const last = n > 0 ? &pieces[n - 1].point : nullptr;
    const AutomationPoint* const next = n + 1 < pieces.size() ? &pieces[n + 1].point : nullptr;
    if (last == nullptr || next == nullptr) {
        const AutomationPoint* const other = last != nullptr ? last : next;
        return other != nullptr && other->value == point.value;
    }
    if (next->tick == point.tick) {
        // It is only where a line before it ends.
        return next->value == point.value || holds_after(*last, range);
    }
    if (last->value != point.value) {
        return false;
    }
    return next->value == point.value || (holds_after(*last, range) && holds_after(point, range));
}

AutomationPoints joined(Pieces pieces, const DestinationRange& range)
{
    for (std::size_t n = pieces.size(); n-- > 0;) {
        if (pieces[n].made && changes_nothing(pieces, n, range)) {
            pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(n));
        }
    }
    AutomationPoints points;
    points.reserve(pieces.size());
    for (const Piece& piece : pieces) {
        // The part that is put in can bring two at its end, where the rest begins.
        if (points.size() > 1 && points[points.size() - 2].tick == piece.point.tick) {
            points.back() = piece.point;
        } else {
            points.push_back(piece.point);
        }
    }
    return points;
}

void add(Pieces& to, Pieces more)
{
    std::ranges::move(more, std::back_inserter(to));
}

// ---- Simplifying -------------------------------------------------------------------------

struct Deviation {
    double most = 0.0;
    std::size_t at = 0; // the point nearest to where it is
};

// What puts one line, or one held value, from point `first` to point `last` in place of all that
// is between them.
class Simplifier {
public:
    Simplifier(const AutomationPoints& points, const DestinationRange& range, double tolerance)
        : points_(points), range_(range), tolerance_(tolerance), kept_(points.size())
    {
        travels_.reserve(points.size());
        for (const AutomationPoint& point : points) {
            travels_.push_back(travel_of(point, range));
        }
    }

    AutomationPoints run()
    {
        if (points_.empty()) {
            return {};
        }
        kept_.back().kept = true;
        std::vector<std::pair<std::size_t, std::size_t>> spans{{0, points_.size() - 1}};
        while (!spans.empty()) {
            const auto [first, last] = spans.back();
            spans.pop_back();
            kept_[first].kept = true;
            if (last <= first + 1) {
                continue;
            }
            const bool holds = holds_after(points_[first], range_);
            Deviation away = deviation(first, last, holds);
            bool line = !holds;
            if (holds && away.most > tolerance_ && range_.steps == 0) {
                if (const Deviation other = deviation(first, last, false);
                    other.most <= tolerance_) {
                    away = other;
                    line = true;
                }
            }
            if (away.most <= tolerance_) {
                kept_[first].straight = line;
                continue;
            }
            const std::size_t between = std::clamp(away.at, first + 1, last - 1);
            spans.emplace_back(first, between);
            spans.emplace_back(between, last);
        }
        AutomationPoints result;
        for (std::size_t n = 0; n < points_.size(); ++n) {
            if (!kept_[n].kept) {
                continue;
            }
            result.push_back(points_[n]);
            if (kept_[n].straight) {
                result.back().curve = 0.0;
                result.back().hold = false;
            }
        }
        return result;
    }

private:
    struct Kept {
        bool kept = false;
        bool straight = false; // a line to the next one kept, whatever was there
    };

    [[nodiscard]] Deviation deviation(std::size_t first, std::size_t last, bool holds) const
    {
        const double start = travels_[first];
        const Tick from = points_[first].tick;
        const Tick lasts = points_[last].tick - from;
        const double rise = holds ? 0.0 : travels_[last] - start;
        const auto line_at = [&](Tick tick) {
            return lasts == 0 ? start
                              : start + rise * static_cast<double>(tick - from)
                                            / static_cast<double>(lasts);
        };
        Deviation worst;
        const auto note = [&](double away, std::size_t at) {
            if (std::abs(away) > worst.most) {
                worst = {std::abs(away), at};
            }
        };
        for (std::size_t n = first; n < last; ++n) {
            const double line_from = line_at(points_[n].tick);
            const double line_to = line_at(points_[n + 1].tick);
            if (points_[n].tick == points_[n + 1].tick) {
                continue; // heard for no time
            }
            note(travels_[n] - line_from, n);
            if (holds_after(points_[n], range_)) {
                note(travels_[n] - line_to, n + 1);
                continue;
            }
            note(travels_[n + 1] - line_to, n + 1);
            // In between a bent line is furthest away where it is as steep as the other.
            const double height = travels_[n + 1] - travels_[n];
            const double w = weight_of(points_[n].curve);
            const double steep = height * w / (line_to - line_from);
            if (points_[n].curve == 0.0 || !(steep > 0.0) || !std::isfinite(steep)) {
                continue;
            }
            const double x = (std::sqrt(steep) - w) / (1.0 - w);
            if (x > 0.0 && x < 1.0) {
                note(travels_[n] + bent(x, points_[n].curve) * height
                         - std::lerp(line_from, line_to, x),
                     x < 0.5 ? n : n + 1);
            }
        }
        return worst;
    }

    const AutomationPoints& points_;
    const DestinationRange& range_;
    double tolerance_;
    std::vector<double> travels_;
    std::vector<Kept> kept_;
};

} // namespace

AutomationPoints part_of(const AutomationPoints& points, const DestinationRange& range, Tick from,
                         Tick to)
{
    if (points.empty() || from >= to) {
        return {};
    }
    Pieces first = from_on(points, range, from);
    AutomationPoints rest;
    for (const Piece& piece : first) {
        rest.push_back(piece.point);
    }
    AutomationPoints part;
    for (const Piece& piece : before(rest, range, to)) {
        part.push_back(piece.point);
        part.back().tick -= from;
    }
    return part;
}

AutomationPoints with_part(const AutomationPoints& points, const DestinationRange& range,
                           double level, Tick from, Tick to, const AutomationPoints& part)
{
    if (from >= to) {
        return points;
    }
    if (points.empty() && part.empty()) {
        return {};
    }
    const AutomationPoints around =
        points.empty() ? AutomationPoints{{.tick = 0, .value = level}} : points;
    Pieces pieces = before(around, range, from);
    if (points.empty()) {
        pieces.erase(pieces.begin(), pieces.end() - 1);
    }
    for (AutomationPoint point : part) {
        if (point.tick >= 0 && point.tick <= to - from) {
            point.tick += from;
            pieces.push_back({point});
        }
    }
    if (!part.empty() && pieces.back().point.tick < to && !pieces.back().made) {
        // The last point of the part has its value up to the end.
        AutomationPoint end = pieces.back().point;
        end.tick = to;
        pieces.push_back({end, true});
    }
    add(pieces, from_on(around, range, to));
    return joined(std::move(pieces), range);
}

AutomationPoints with_time_inserted(const AutomationPoints& points, const DestinationRange& range,
                                    Tick at, Tick length)
{
    if (points.empty() || length <= 0) {
        return points;
    }
    Pieces pieces = before(points, range, at);
    if (!pieces.empty() && pieces.back().made) {
        pieces.back().point.hold = true;
    }
    Pieces rest = from_on(points, range, at);
    move(rest, length);
    add(pieces, std::move(rest));
    return joined(std::move(pieces), range);
}

AutomationPoints without_time(const AutomationPoints& points, const DestinationRange& range,
                              Tick from, Tick to)
{
    if (points.empty() || from >= to) {
        return points;
    }
    Pieces pieces = before(points, range, from);
    Pieces rest = from_on(points, range, to);
    move(rest, from - to);
    add(pieces, std::move(rest));
    return joined(std::move(pieces), range);
}

AutomationPoints simplified(const AutomationPoints& points, const DestinationRange& range,
                            double tolerance, Tick from, Tick to)
{
    const auto first = std::ranges::lower_bound(points, from, {}, &AutomationPoint::tick);
    const auto last = std::ranges::upper_bound(points, to, {}, &AutomationPoint::tick);
    if (last - first < 2) {
        return points;
    }
    const AutomationPoints within(first, last);
    AutomationPoints result(points.begin(), first);
    std::ranges::copy(Simplifier(within, range, tolerance).run(), std::back_inserter(result));
    result.insert(result.end(), last, points.end());
    // One value throughout needs no second point.
    const auto untouched = static_cast<std::size_t>(first - points.begin());
    while (last == points.end() && result.size() > untouched + 1 && result.size() > 1
           && result.back().value == result[result.size() - 2].value) {
        result.pop_back();
    }
    return result;
}

AutomationPoints shape_points(AutomationShape shape, int cycles, Tick length, double low,
                              double high, const DestinationRange& range)
{
    AutomationPoints points;
    if (length <= 0) {
        return points;
    }
    const auto add_point = [&](double cycle, double height, double curve = 0.0,
                               bool hold = false) {
        const auto tick =
            std::llround(static_cast<double>(length) * cycle / static_cast<double>(cycles));
        points.push_back({.tick = tick,
                          .value = range.setting_at(
                              std::clamp(std::lerp(low, high, height), 0.0, 1.0)),
                          .curve = curve,
                          .hold = hold});
    };
    if (shape == AutomationShape::line) {
        cycles = 1;
        shape = AutomationShape::ramp_up;
    }
    cycles = std::max(cycles, 1);
    const auto height_at = [shape](double phase) {
        switch (shape) {
        case AutomationShape::sine: return 0.5 + 0.5 * std::sin(2.0 * std::numbers::pi * phase);
        case AutomationShape::triangle: return 1.0 - std::abs(2.0 * phase - 1.0);
        case AutomationShape::ramp_down: return 1.0 - phase;
        case AutomationShape::square: return phase < 0.5 ? 1.0 : 0.0;
        case AutomationShape::line:
        case AutomationShape::ramp_up: break;
        }
        return phase;
    };
    if (range.steps > 0 && shape != AutomationShape::square) {
        // Only its points are heard, so there is one wherever the value changes.
        constexpr int places = 64;
        for (int n = 0; n < cycles * places; ++n) {
            add_point(static_cast<double>(n) / places,
                      height_at(static_cast<double>(n % places) / places));
            const std::size_t count = points.size();
            if (count > 1
                && (points[count - 2].value == points.back().value
                    || points[count - 2].tick == points.back().tick)) {
                points.pop_back();
            }
        }
        return points;
    }
    for (int n = 0; n < cycles; ++n) {
        const double at = n;
        switch (shape) {
        case AutomationShape::sine: {
            // So many bent lines are within a third of a percent of it.
            constexpr int parts = 16;
            for (int part = 0; part < parts; ++part) {
                const double from = height_at(static_cast<double>(part) / parts);
                const double to = height_at(static_cast<double>(part + 1) / parts);
                const double middle = height_at((part + 0.5) / parts);
                add_point(at + static_cast<double>(part) / parts, from,
                          std::clamp(((middle - from) / (to - from) - 0.5) / 0.4, -1.0, 1.0));
            }
            break;
        }
        case AutomationShape::triangle:
            add_point(at, 0.0);
            add_point(at + 0.5, 1.0);
            break;
        case AutomationShape::square:
            add_point(at, 1.0, 0.0, true);
            add_point(at + 0.5, 0.0, 0.0, true);
            break;
        case AutomationShape::line:
        case AutomationShape::ramp_up:
        case AutomationShape::ramp_down:
            add_point(at, height_at(0.0));
            add_point(at + 1.0, height_at(1.0));
            break;
        }
    }
    if (shape == AutomationShape::sine) {
        add_point(cycles, 0.5);
    } else if (shape == AutomationShape::triangle) {
        add_point(cycles, 0.0);
    }
    return points;
}

AutomationPoints converted(AutomationPoints points, const DestinationRange& from,
                           const DestinationRange& to)
{
    if (from == to) {
        return points;
    }
    for (AutomationPoint& point : points) {
        point.value = to.setting_at(travel_of(point, from));
    }
    return points;
}

void append_part(AutomationPoints& points, const AutomationPoints& part, Tick at)
{
    if (part.empty()) {
        return;
    }
    if (!points.empty()) {
        AutomationPoint& last = points.back();
        last.hold = last.hold || last.tick < at;
        // One where the part begins gives way if it says the same, or if there is another.
        if (last.tick == at && part.front().tick == 0
            && (last.value == part.front().value
                || (points.size() > 1 && points[points.size() - 2].tick == at))) {
            points.pop_back();
        }
    }
    for (AutomationPoint point : part) {
        point.tick += at;
        points.push_back(point);
    }
}

AutomationPoints with_ticks(AutomationPoints points, const std::function<Tick(Tick)>& to)
{
    AutomationPoints kept;
    for (AutomationPoint& point : points) {
        point.tick = std::max<Tick>(to(point.tick), 0);
        if (kept.size() > 1 && kept[kept.size() - 2].tick == point.tick) {
            kept.erase(kept.end() - (point.tick == 0 ? 2 : 1));
        }
        kept.push_back(point);
    }
    return kept;
}

AutomationPoints turned_by(const AutomationPoints& points, const DestinationRange& range,
                           Tick length, Tick by)
{
    by = ((by % length) + length) % length;
    if (by == 0) {
        return points;
    }
    AutomationPoints turned = part_of(points, range, by, length);
    append_part(turned, part_of(points, range, 0, by), length - by);
    return turned;
}

} // namespace evenflow::engine
