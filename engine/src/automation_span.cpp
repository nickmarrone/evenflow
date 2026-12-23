// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/automation_span.hpp>

#include <evenflow/engine/automation_edit.hpp>

#include <algorithm>
#include <type_traits>
#include <utility>
#include <variant>

namespace evenflow::engine {
namespace {

// Of a plugin that is not there now, what its points reach: enough to cut a line in two.
DestinationReach reach_for(const Project& project, const DestinationSurroundings& around,
                           const ModulationDestination& destination,
                           const AutomationPoints& points)
{
    if (const auto reach = destination_reach(project, around, destination)) {
        return *reach;
    }
    DestinationRange range;
    for (const AutomationPoint& point : points) {
        range.min = std::min(range.min, point.value);
        range.max = std::max(range.max, point.value);
    }
    return {.range = range, .base_value = points.empty() ? 0.0 : points.front().value};
}

template <class Edit> // the points and their range, to the new points
void edit_all(Project& project, const DestinationSurroundings& around, const Edit& edit)
{
    const std::vector<AutomationLane> lanes = project.lanes(); // which share their points
    for (const AutomationLane& lane : lanes) {
        const auto reach = reach_for(project, around, lane.destination, lane.points());
        project.set_automation(lane.destination, edit(lane.points(), reach.range));
    }
}

} // namespace

std::vector<LanePart> automation_of(const Project& project, const DestinationSurroundings& around,
                                    TrackId track, Tick from, Tick to,
                                    const std::function<bool(const ModulationDestination&)>& takes)
{
    std::vector<LanePart> parts;
    for (const AutomationLane& lane : project.lanes()) {
        if (project.track_of(lane.destination) == track && (!takes || takes(lane.destination))) {
            const auto reach = reach_for(project, around, lane.destination, lane.points());
            parts.push_back({lane.destination, part_of(lane.points(), reach.range, from, to)});
        }
    }
    return parts;
}

void put_automation(Project& project, const DestinationSurroundings& around,
                    const ModulationDestination& destination, Tick from, Tick to,
                    const AutomationPoints& points)
{
    if (!project.has(destination)) {
        return;
    }
    const AutomationLane* const lane = project.lane(destination);
    const AutomationPoints there = lane != nullptr ? lane->points() : AutomationPoints();
    const auto reach = reach_for(project, around, destination, there.empty() ? points : there);
    project.set_automation(destination,
                           with_part(there, reach.range, reach.base_value, from, to, points));
}

void insert_automation_time(Project& project, const DestinationSurroundings& around, Tick at,
                            Tick length)
{
    edit_all(project, around, [&](const AutomationPoints& points, const DestinationRange& range) {
        return with_time_inserted(points, range, at, length);
    });
}

void remove_automation_time(Project& project, const DestinationSurroundings& around, Tick from,
                            Tick to)
{
    edit_all(project, around, [&](const AutomationPoints& points, const DestinationRange& range) {
        return without_time(points, range, from, to);
    });
}

std::optional<ModulationDestination> on_track(const ModulationDestination& destination,
                                              TrackId track) noexcept
{
    return std::visit(
        [track]<class To>(To to) -> std::optional<ModulationDestination> {
            if constexpr (std::is_same_v<To, TrackVolumeDestination>
                          || std::is_same_v<To, TrackPanDestination>
                          || std::is_same_v<To, TrackMuteDestination>
                          || std::is_same_v<To, SendLevelDestination>) {
                to.track = track;
                return to;
            } else {
                return std::nullopt;
            }
        },
        destination);
}

} // namespace evenflow::engine
