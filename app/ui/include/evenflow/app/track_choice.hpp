// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>

#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// A track that could be an input or output of another. One that would close a loop
// is not to be offered: `loop` then says which, and is empty otherwise (TRK-27).
struct TrackChoice {
    engine::TrackId id{};
    std::string name;
    std::string loop;
    // For an input: a further output of a plugin on that track, in place of its sound
    // (PLG-60).
    std::optional<engine::PluginOutput> output{};
};

// "A > B > A", for the tracks of a loop; empty if there are none.
[[nodiscard]] inline std::string loop_text(const engine::Project& project,
                                           const std::vector<engine::TrackId>& loop)
{
    std::string text;
    for (const engine::TrackId track : loop) {
        text += project.track(track).name + " > ";
    }
    return loop.empty() ? text : text + project.track(loop.front()).name;
}

} // namespace evenflow::app
