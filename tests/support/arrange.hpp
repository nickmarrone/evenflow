// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Short ways to lay out a Project for a test, by the edits the app makes.

#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <vector>

namespace evenflow::test {

// Copies a clip, from a Slot or the Timeline, to the Timeline of `track`, and returns the
// copy's id.
inline engine::ClipId copy_to_timeline(engine::Project& project, engine::ClipId clip,
                                       engine::TrackId track, engine::Tick position)
{
    return project.place_clip(track, project.as_on_timeline(clip), position);
}

// Moves the end of a clip on the Timeline, as far as it goes, so that it plays for `length`.
inline void set_timeline_length(engine::Project& project, engine::ClipId clip, engine::Tick length)
{
    const engine::Tick start = project.find_clip(clip).value().timeline->position;
    project.trim_clip(clip, start, start + length);
}

// Puts `track` at the end of `group`, or out of every Group, after the outermost it was in.
inline void set_track_group(engine::Project& project, engine::TrackId track,
                            std::optional<engine::TrackId> group)
{
    const std::vector<engine::Track>& tracks = project.tracks();
    const auto at = [&](engine::TrackId id) {
        return std::ranges::find(tracks, id, &engine::Track::id);
    };
    auto around = at(track);
    if (around != tracks.end() && around->group == group) {
        return;
    }
    std::optional<engine::TrackId> before;
    if (!group && around != tracks.end()) {
        while (around->group) {
            around = at(*around->group);
        }
        // The next that is in no Group.
        const auto next = std::find_if(around + 1, tracks.end(),
                                       [](const engine::Track& each) { return !each.group; });
        if (next != tracks.end()) {
            before = next->id;
        }
    }
    project.place_tracks({track}, group, before);
}

} // namespace evenflow::test
