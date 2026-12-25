// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/automation.hpp>

#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/lfo.hpp>

#include <algorithm>
#include <cstddef>
#include <variant>

namespace evenflow::engine {

bool can_be_automated(const ModulationDestination& destination) noexcept
{
    return !std::holds_alternative<VoicePitchDestination>(destination)
           && !std::holds_alternative<NotesJackDestination>(destination);
}

bool holds_after(const AutomationPoint& point, const DestinationRange& range) noexcept
{
    return point.hold || range.steps > 1;
}

double travel_at(const AutomationPoints& points, const DestinationRange& range, Tick tick) noexcept
{
    const auto travel = [&range](const AutomationPoint& point) {
        return std::clamp(range.travel_of_setting(point.value), 0.0, 1.0);
    };
    const auto next = std::ranges::upper_bound(points, tick, {}, &AutomationPoint::tick);
    if (next == points.begin()) {
        return travel(points.front());
    }
    const AutomationPoint& from = *(next - 1);
    const double start = travel(from);
    if (next == points.end() || holds_after(from, range)) {
        return start;
    }
    const double part = static_cast<double>(tick - from.tick)
                        / static_cast<double>(next->tick - from.tick);
    return start + bent(part, from.curve) * (travel(*next) - start);
}

std::optional<std::string> order_refusal(const AutomationPoints& points)
{
    for (std::size_t n = 0; n < points.size(); ++n) {
        const AutomationPoint& point = points[n];
        if (point.tick < 0) {
            return "a point is at tick 0 or later";
        }
        if (n > 0 && point.tick < points[n - 1].tick) {
            return "points follow each other in time";
        }
        if (n > 1 && point.tick == points[n - 2].tick) {
            return "at most two points are at one tick";
        }
        // Written so that it refuses a NaN too.
        if (!(point.curve >= AutomationPoint::min_curve
              && point.curve <= AutomationPoint::max_curve)) {
            return "a point's curve is from -1 to 1";
        }
    }
    return std::nullopt;
}

std::optional<std::string> points_refusal(const Project& project,
                                          const ModulationDestination& destination,
                                          const AutomationPoints& points)
{
    if (!can_be_automated(destination)) {
        return "the pitch of a voice cannot be automated";
    }
    if (auto refused = order_refusal(points)) {
        return refused;
    }
    for (const AutomationPoint& point : points) {
        if (range_end_refusal(project, destination, point.value)) {
            return "a point's value is one that its parameter can have";
        }
    }
    return std::nullopt;
}

} // namespace evenflow::engine
