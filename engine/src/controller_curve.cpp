// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/controller_curve.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {
namespace {

std::vector<ControllerCurve::Step> steps_of(const DestinationRange& range,
                                            const AutomationPoints& points)
{
    std::vector<ControllerCurve::Step> steps;
    const auto add = [&steps](Tick tick, double value) {
        const auto step = static_cast<std::int16_t>(std::lround(value));
        if (!steps.empty() && steps.back().tick == tick) {
            steps.back().value = step; // it jumps there
            if (steps.size() > 1 && steps[steps.size() - 2].value == step) {
                steps.pop_back();
            }
        } else if (steps.empty() || steps.back().value != step) {
            steps.push_back({.tick = tick, .value = step});
        }
    };
    for (std::size_t n = 0; n < points.size(); ++n) {
        const AutomationPoint& from = points[n];
        add(from.tick, from.value);
        if (n + 1 == points.size() || from.hold || from.value == points[n + 1].value) {
            continue;
        }
        const AutomationPoints slope{from, points[n + 1]};
        for (Tick tick = from.tick + ControllerCurve::least_apart; tick < points[n + 1].tick;
             tick += ControllerCurve::least_apart) {
            add(tick, range.min + travel_at(slope, range, tick) * (range.max - range.min));
        }
    }
    return steps;
}

} // namespace

ControllerCurve::ControllerCurve(MidiController of, AutomationPoints points) : controller(of)
{
    std::vector<Step> steps = steps_of(of.range(), points);
    made_ = std::make_shared<const Made>(
        Made{.points = std::move(points), .steps = std::move(steps)});
}

int ControllerCurve::value_at(Tick tick) const noexcept EVENFLOW_REALTIME
{
    const std::vector<Step>& all = made_->steps;
    const auto next = std::ranges::upper_bound(all, tick, {}, &Step::tick);
    return next == all.begin() ? next->value : std::prev(next)->value;
}

std::optional<Tick> ControllerCurve::next_change(Tick tick) const noexcept EVENFLOW_REALTIME
{
    const std::vector<Step>& all = made_->steps;
    const auto next = std::ranges::upper_bound(all, tick, {}, &Step::tick);
    return next != all.end() ? std::optional(next->tick) : std::nullopt;
}

std::optional<std::string> points_refusal(const MidiController& controller,
                                          const AutomationPoints& points)
{
    if (!controller.valid()) {
        return "a controller with a curve is from 0 to 119";
    }
    if (points.empty()) {
        return "a curve has at least one point";
    }
    const DestinationRange range = controller.range();
    if (!std::ranges::all_of(points, [&range](const AutomationPoint& point) {
            return point.value >= range.min && point.value <= range.max
                   && point.value == std::round(point.value);
        })) {
        return "a point is at one of the controller's steps";
    }
    return order_refusal(points);
}

void ControllerTake::add(Tick tick, const MidiMessage& message)
{
    const auto controller = MidiController::of(message);
    if (!controller) {
        return;
    }
    AutomationPoints& points = points_[*controller];
    if (points.empty() && controller->rests() && tick > 0) {
        points.push_back({.tick = 0, .value = 0.0, .hold = true});
    }
    const double value = MidiController::step_of(message);
    if (!points.empty() && points.back().tick == tick) {
        points.pop_back(); // only the last of them is left
    }
    if (points.empty() || points.back().value != value) {
        points.push_back({.tick = tick, .value = value, .hold = true});
    }
}

std::vector<ControllerCurve> ControllerTake::curves() const
{
    std::vector<ControllerCurve> all;
    for (const auto& [controller, points] : points_) {
        if (points.size() > 1 || !controller.rests() || points.front().value != 0.0) {
            all.emplace_back(controller, points);
        }
    }
    return all;
}

AutomationPoints part_of(const ControllerCurve& curve, Tick from, Tick to)
{
    AutomationPoints part = part_of(curve.points(), curve.controller.range(), from, to);
    AutomationPoints kept;
    for (AutomationPoint& point : part) {
        point.value = std::round(point.value); // where it cut a slope
        const bool same = !kept.empty() && kept.back().value == point.value;
        if (same && (point.hold || point.tick == to - from)) {
            kept.back().hold = true;
        } else {
            kept.push_back(point);
        }
    }
    return kept;
}

void put_controller(std::vector<ControllerCurve>& curves, const MidiController& controller,
                    Tick from, Tick to, const AutomationPoints& part)
{
    const auto found = std::ranges::find(curves, controller, &ControllerCurve::controller);
    AutomationPoints points;
    if (found == curves.end() && !controller.rests()) {
        points = part;
        for (AutomationPoint& point : points) {
            point.tick += from;
        }
    } else {
        points = with_part(found != curves.end() ? found->points() : AutomationPoints{},
                           controller.range(), 0.0, from, to, part);
    }
    for (AutomationPoint& point : points) {
        point.value = std::round(point.value); // where it cut a slope
    }
    if (points.empty()) {
        return;
    }
    ControllerCurve curve(controller, std::move(points));
    if (found != curves.end()) {
        *found = std::move(curve);
    } else {
        curves.push_back(std::move(curve));
        std::ranges::sort(curves, {}, &ControllerCurve::controller);
    }
}

} // namespace evenflow::engine
