// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/automation.hpp>

#include <evenflow/engine/destination_kinds.hpp>

#include <cstddef>
#include <variant>

namespace evenflow::engine {

bool can_be_automated(const ModulationDestination& destination) noexcept
{
    return !std::holds_alternative<VoicePitchDestination>(destination);
}

std::optional<std::string> points_refusal(const Project& project,
                                          const ModulationDestination& destination,
                                          const AutomationPoints& points)
{
    if (!can_be_automated(destination)) {
        return "the pitch of a voice cannot be automated";
    }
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
        if (range_end_refusal(project, destination, point.value)) {
            return "a point's value is one that its parameter can have";
        }
    }
    return std::nullopt;
}

} // namespace evenflow::engine
