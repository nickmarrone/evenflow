// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/automation_span.hpp>

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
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

std::vector<LanePart> automation_in(const Project& project, const DestinationSurroundings& around,
                                    const TimelineClip& clip)
{
    const ClipPath path = path_of(clip, project.tempo());
    // How long it is, in the ticks of its curves.
    const auto lasts =
        static_cast<Tick>(std::ceil(static_cast<double>(path.lasts) * path.per_tick - 1.0e-6));
    std::vector<LanePart> parts;
    for (const ClipAutomation& automation :
         clip.clip ? clip.clip->automation : clip.midi_clip->automation) {
        const AutomationPoints& points = automation.curve.points();
        const DestinationRange range =
            reach_for(project, around, automation.curve.destination, points).range;
        const bool loops = automation.length || path.loops;
        const Tick begin = automation.length ? 0 : path.loop_begin;
        const Tick end = automation.length ? *automation.length
                         : loops           ? path.loop_end
                                           : std::numeric_limits<Tick>::max();
        Tick place = automation.length ? 0 : path.start;
        AutomationPoints heard;
        for (Tick at = 0; at < lasts;) {
            const Tick pass = std::min(end - place, lasts - at);
            append_part(heard, part_of(points, range, place, place + pass), at);
            at += pass;
            place = begin;
        }
        if (path.per_tick != 1.0) {
            heard = with_ticks(std::move(heard), [&path](Tick at) {
                return std::min(static_cast<Tick>(std::llround(static_cast<double>(at)
                                                               / path.per_tick)),
                                path.lasts);
            });
        }
        parts.push_back({automation.curve.destination, std::move(heard)});
    }
    return parts;
}

AutomationPoints for_clip(const Project& project, const DestinationSurroundings& around,
                          const LanePart& lane, Tick at, const TimelineClip& clip)
{
    const ClipPath path = path_of(clip, project.tempo());
    const DestinationRange range =
        reach_for(project, around, lane.destination, lane.points).range;
    const Tick first =
        path.loops ? std::min(path.loop_end - path.start, path.lasts) : path.lasts;
    AutomationPoints points;
    if (path.loops && path.loop_begin < path.start && path.lasts > first) {
        // What the loop has before the start marker is heard first in its second pass.
        const Tick before = std::min(path.start - path.loop_begin, path.lasts - first);
        append_part(points, part_of(lane.points, range, at + first, at + first + before),
                    path.loop_begin);
    }
    const AutomationPoints pass = with_ticks(part_of(lane.points, range, at, at + first),
                                             [&path](Tick on) {
                                                 return static_cast<Tick>(std::llround(
                                                     static_cast<double>(on) * path.per_tick));
                                             });
    append_part(points, pass, path.start);
    return points;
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
