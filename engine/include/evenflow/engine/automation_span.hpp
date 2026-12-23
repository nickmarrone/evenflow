// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Edits of the automation of a whole Project over a stretch of time (TED-15 to TED-17). The
// range of a parameter can be known only to its plugin or CV output, which is why they are not
// the Project's own: each is given what to ask.

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>

#include <functional>
#include <optional>
#include <vector>

namespace evenflow::engine {

// What one Lane does over a stretch of time, with ticks counted from its start.
struct LanePart {
    ModulationDestination destination;
    AutomationPoints points;
};

// Of each Lane of what is on the track, but for those that `takes` says no to.
[[nodiscard]] std::vector<LanePart>
automation_of(const Project& project, const DestinationSurroundings& around, TrackId track,
              Tick from, Tick to,
              const std::function<bool(const ModulationDestination&)>& takes = {});

// Puts these points from `from` up to `to` in the Lane of the Destination, as with_part() does;
// a Lane is made if there is none. Does nothing if the Destination is not there.
void put_automation(Project& project, const DestinationSurroundings& around,
                    const ModulationDestination& destination, Tick from, Tick to,
                    const AutomationPoints& points);

// What the Clip Automation of a clip, as Project::as_on_timeline() gives it, does over the
// clip's length on the Timeline, pass by pass (CLA-5).
[[nodiscard]] std::vector<LanePart> automation_in(const Project& project,
                                                  const DestinationSurroundings& around,
                                                  const TimelineClip& clip);
// What a Lane does over the length of a clip of the Timeline, which starts `at` ticks into the
// part, as the points of its Clip Automation in a Slot: what comes in its first pass (CLA-5).
[[nodiscard]] AutomationPoints for_clip(const Project& project,
                                        const DestinationSurroundings& around,
                                        const LanePart& lane, Tick at, const TimelineClip& clip);

// Goes with Project::insert_time() and Project::remove_time() for all Lanes, Main's too.
void insert_automation_time(Project& project, const DestinationSurroundings& around, Tick at,
                            Tick length);
void remove_automation_time(Project& project, const DestinationSurroundings& around, Tick from,
                            Tick to);

// The same setting of another track (TED-17): its volume, pan, mute or Send to the same Return.
// None for anything else.
[[nodiscard]] std::optional<ModulationDestination>
on_track(const ModulationDestination& destination, TrackId track) noexcept;

} // namespace evenflow::engine
