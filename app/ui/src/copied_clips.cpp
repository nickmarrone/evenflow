// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/copied_clips.hpp>

#include <evenflow/engine/groove.hpp>

#include <algorithm>
#include <optional>

namespace evenflow::app {

std::size_t CopiedClips::count() const noexcept
{
    std::size_t all = 0;
    for (const Row& row : rows) {
        all += row.clips.size();
    }
    return all;
}

void bring_groove(engine::Project& project, engine::ClipId put,
                  const std::vector<engine::Groove>& grooves)
{
    const auto place = project.find_clip(put);
    std::optional<engine::GrooveUse> use = place ? place->basics().groove : std::nullopt;
    if (!use) {
        return;
    }
    const auto its = std::ranges::find(grooves, use->groove, &engine::Groove::id);
    if (its == grooves.end()) {
        use.reset();
    } else {
        use->groove = project.add_groove(*its);
    }
    project.set_clip_groove(put, use);
}

std::size_t automation_in(const engine::TimelineClip& clip) noexcept
{
    return clip.clip->automation.size();
}

std::string left_behind(std::size_t parameters)
{
    if (parameters == 0) {
        return {};
    }
    return parameters == 1
               ? "One parameter's automation in the clip stayed behind: the track does not have it."
               : "The automation of " + std::to_string(parameters)
                     + " parameters in the clip stayed behind: the track does not have them.";
}

std::string left_out(std::size_t clips)
{
    if (clips == 0) {
        return {};
    }
    return (clips == 1 ? std::string("1 clip was") : std::to_string(clips) + " clips were")
           + " left out: there is no track of the kind below.";
}

} // namespace evenflow::app
