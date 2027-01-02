// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/automation_span.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace evenflow::app {

// Clips as they were when they were copied or taken along, from Slots or the Timeline (TED-15,
// TED-19): by the tracks they were on, from the top, each with its position on the Timeline
// counted from the start of what was copied. Their ids are good for nothing: each paste gives
// new ones.
struct CopiedClips {
    struct Row {
        bool midi = false;
        std::vector<engine::TimelineClip> clips{};
        // From Slots: how many Scenes each was below the first of them all. Else they go into
        // Slots one below the other.
        std::vector<std::size_t> below{};
        [[nodiscard]] std::size_t scene_of(std::size_t clip) const noexcept
        {
            return clip < below.size() ? below[clip] : clip;
        }
        // The automation that goes with them (TED-17), and with a time selection (TED-15).
        struct Automation {
            engine::Tick from = 0; // counted as the clips' positions are
            engine::Tick to = 0;
            std::vector<engine::LanePart> parts{};
        };
        std::vector<Automation> automation{};
        engine::TrackId track{}; // that it was on, where all of it can go back to
    };
    std::vector<Row> rows{};
    std::vector<engine::Groove> grooves{}; // of the Project that they are from
    [[nodiscard]] std::size_t count() const noexcept;
};

// Gives a clip that was put into the Project its groove there (GRV-3), which may be gone from it
// by now, or never have been in it.
void bring_groove(engine::Project& project, engine::ClipId put,
                  const std::vector<engine::Groove>& grooves);

// How many parameters the clip has Clip Automation for (CLA-1).
[[nodiscard]] std::size_t automation_in(const engine::TimelineClip& clip) noexcept;
// What to say when so many of these are not on the track that it went to (CLA-6); nothing for
// none.
[[nodiscard]] std::string left_behind(std::size_t parameters);
// What to say when so many of them found no track of their kind; nothing for none.
[[nodiscard]] std::string left_out(std::size_t clips);

} // namespace evenflow::app
