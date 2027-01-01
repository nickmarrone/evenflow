// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/note_curves.hpp>

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/midi_clip_transforms.hpp>
#include <evenflow/engine/note_curve_range.hpp>
#include <evenflow/engine/recorded_voltage.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::engine {
namespace {

constexpr std::array kinds{NoteExpressionKind::bend, NoteExpressionKind::pressure,
                           NoteExpressionKind::slide};

constexpr std::size_t place(NoteExpressionKind kind) noexcept
{
    return static_cast<std::size_t>(kind);
}

double value_of(const AutomationPoints& points, NoteExpressionKind kind, Tick tick)
{
    const DestinationRange range = range_of(kind);
    return range.min + travel_at(points, range, tick) * (range.max - range.min);
}

void add_steps(std::vector<NoteCurves::Step>& steps, NoteExpressionKind kind,
               const AutomationPoints& points)
{
    std::optional<double> last;
    const auto add = [&](Tick tick, double value) {
        if (!last || value != *last) {
            steps.push_back({.tick = tick, .kind = kind, .value = value});
            last = value;
        }
    };
    for (std::size_t n = 0; n < points.size(); ++n) {
        const AutomationPoint& from = points[n];
        if (n + 1 < points.size() && points[n + 1].tick == from.tick) {
            continue; // it jumps on from here at once
        }
        add(from.tick, from.value);
        if (n + 1 == points.size() || from.hold || from.value == points[n + 1].value) {
            continue;
        }
        const AutomationPoints slope{from, points[n + 1]};
        for (Tick tick = from.tick + NoteCurves::least_apart; tick < points[n + 1].tick;
             tick += NoteCurves::least_apart) {
            add(tick, value_of(slope, kind, tick));
        }
    }
}

} // namespace

NoteCurves::NoteCurves(Points points)
{
    if (std::ranges::all_of(points, &AutomationPoints::empty)) {
        return;
    }
    std::vector<Step> steps;
    for (const NoteExpressionKind kind : kinds) {
        add_steps(steps, kind, points[place(kind)]);
    }
    std::ranges::stable_sort(steps, {}, &Step::tick);
    made_ = std::make_shared<const Made>(
        Made{.points = std::move(points), .steps = std::move(steps)});
}

const AutomationPoints& NoteCurves::points(NoteExpressionKind kind) const noexcept
{
    static const AutomationPoints nothing;
    return made_ ? made_->points[place(kind)] : nothing;
}

double NoteCurves::value_at(NoteExpressionKind kind, Tick tick) const noexcept EVENFLOW_REALTIME
{
    if (!made_ || made_->points[place(kind)].empty()) {
        return neutral(kind);
    }
    std::optional<double> value;
    for (const Step& step : steps()) {
        if (step.kind == kind) {
            if (value && step.tick > tick) {
                break;
            }
            value = step.value; // the first one counts before it too
        }
    }
    return value.value_or(neutral(kind));
}

NoteCurves NoteCurves::heard(const std::vector<Heard>& told)
{
    constexpr double rests = 0.05; // in seconds
    Points all;
    std::array<double, note_expression_kinds> last{};
    for (const Heard& each : told) {
        const std::size_t which = place(each.now.kind);
        AutomationPoints& points = all[which];
        const AutomationPoint point{.tick = std::max<Tick>(each.tick, 0), .value = each.now.value};
        if (points.empty() && point.tick > 0) {
            points.push_back({.tick = 0, .value = neutral(each.now.kind), .hold = true});
        } else if (!points.empty() && points.back().tick >= point.tick) {
            points.pop_back(); // only the last of them is left
        } else if (!points.empty()) {
            points.back().hold = each.seconds - last[which] > rests;
        }
        points.push_back(point);
        last[which] = each.seconds;
    }
    const bool any = std::ranges::any_of(
        all, [](const AutomationPoints& points) { return !points.empty(); });
    return any ? NoteCurves(std::move(all)).thinned() : NoteCurves();
}

NoteCurves NoteCurves::with(NoteExpressionKind kind, AutomationPoints points) const
{
    Points all = made_ ? made_->points : Points{};
    all[place(kind)] = std::move(points);
    return NoteCurves(std::move(all));
}

NoteCurves NoteCurves::part(Tick from, Tick to) const
{
    if (!made_) {
        return {};
    }
    Points all;
    for (const NoteExpressionKind kind : kinds) {
        all[place(kind)] = part_of(points(kind), range_of(kind), from, to);
    }
    return NoteCurves(std::move(all));
}

NoteCurves NoteCurves::later(Tick by) const
{
    if (!made_ || by == 0) {
        return *this;
    }
    Points all = made_->points;
    for (AutomationPoints& points : all) {
        for (AutomationPoint& point : points) {
            point.tick += by;
        }
    }
    return NoteCurves(std::move(all));
}

NoteCurves NoteCurves::stretched(Tick times, Tick parts) const
{
    if (!made_ || times == parts) {
        return *this;
    }
    Points all;
    for (const NoteExpressionKind kind : kinds) {
        AutomationPoints& made = all[place(kind)];
        for (AutomationPoint point : points(kind)) {
            point.tick = point.tick * times / parts;
            // No more than two are at one tick.
            if (made.size() > 1 && made[made.size() - 2].tick == point.tick) {
                made.back() = point;
            } else {
                made.push_back(point);
            }
        }
    }
    return NoteCurves(std::move(all));
}

NoteCurves NoteCurves::reversed(Tick length) const
{
    const NoteCurves inside = part(0, length);
    if (inside.none()) {
        return {};
    }
    Points all;
    for (const NoteExpressionKind kind : kinds) {
        if (!inside.points(kind).empty()) {
            all[place(kind)] = reversed_points(inside.points(kind), length);
        }
    }
    return NoteCurves(std::move(all));
}

NoteCurves NoteCurves::followed_by(const NoteCurves& next, Tick tick, Tick length) const
{
    if (none() && next.none()) {
        return {};
    }
    Points all;
    for (const NoteExpressionKind kind : kinds) {
        if (points(kind).empty() && next.points(kind).empty()) {
            continue;
        }
        const AutomationPoints rest{{.tick = 0, .value = neutral(kind), .hold = true}};
        const AutomationPoints& first = points(kind).empty() ? rest : points(kind);
        const AutomationPoints& then = next.points(kind).empty() ? rest : next.points(kind);
        all[place(kind)] = with_part(first, range_of(kind), neutral(kind), tick, tick + length,
                                     part_of(then, range_of(kind), 0, length));
    }
    return NoteCurves(std::move(all));
}

NoteCurves NoteCurves::thinned() const
{
    Points all;
    for (const NoteExpressionKind kind : kinds) {
        const AutomationPoints& here = points(kind);
        if (std::ranges::any_of(here, [](const AutomationPoint& point) {
                return point.curve != 0.0;
            })) {
            all[place(kind)] = here; // drawn by hand, with no point too many
            continue;
        }
        std::vector<VoltagePoint> was;
        for (std::size_t n = 0; n < here.size(); ++n) {
            was.push_back({.tick = here[n].tick, .value = here[n].value});
            if (here[n].hold && n + 1 < here.size()) {
                was.push_back({.tick = here[n + 1].tick, .value = here[n].value});
            }
        }
        for (const VoltagePoint& point : engine::thinned(was, most_off(kind))) {
            AutomationPoints& made = all[place(kind)];
            if (made.size() > 1 && made[made.size() - 2].tick == point.tick) {
                made.back().value = point.value;
            } else {
                made.push_back({.tick = point.tick, .value = point.value});
            }
        }
    }
    return NoteCurves(std::move(all));
}

std::size_t NoteCurves::bytes() const noexcept
{
    if (!made_) {
        return 0;
    }
    std::size_t bytes = sizeof(Made) + made_->steps.capacity() * sizeof(Step);
    for (const AutomationPoints& points : made_->points) {
        bytes += points.capacity() * sizeof(AutomationPoint);
    }
    return bytes;
}

std::optional<std::string> points_refusal(NoteExpressionKind kind, const AutomationPoints& points)
{
    const DestinationRange range = range_of(kind);
    if (!std::ranges::all_of(points, [&range](const AutomationPoint& point) {
            return point.value >= range.min && point.value <= range.max;
        })) {
        return kind == NoteExpressionKind::bend ? "a note bends by 96 semitones at most"
                                                : "Pressure and Slide are from 0 to 1";
    }
    return points.empty() ? std::nullopt : order_refusal(points);
}

} // namespace evenflow::engine
