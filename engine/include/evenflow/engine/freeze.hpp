// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What has to be rendered to freeze a track (FRZ-1): the sound after its chain and before its
// strip, of each clip in a Slot and of its Timeline. Whoever has the Project renders the jobs, one
// after the other, and gives their parts to Project::freeze().

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace evenflow::engine {

struct FreezeSettings {
    std::uint32_t sample_rate = 48'000;
    std::uint32_t block_frames = 512;
    // How long the tail of a clip without a loop, and of the Timeline, is at most, in seconds.
    double tail = 30.0;
    // Files that are still to be rendered for other tracks, which may have the same name.
    std::vector<std::filesystem::path> taken = {};
};

struct FreezeJob {
    Project project;
    ExportSettings settings;
    RenderedPart part;
};
struct FreezePlan {
    std::vector<FreezeJob> jobs;
};

// Why a track cannot be frozen, for the user; empty if it can.
[[nodiscard]] std::string freeze_refusal(const Project& project, TrackId track);

// Why it may not sound frozen as it does now (FRZ-6), for the user: what changes its Devices from
// outside the track, by the names of those tracks. Empty if nothing does.
[[nodiscard]] std::string freeze_doubt(const Project& project, TrackId track);

// Whether the tempo is another than what a clip of the frozen track was rendered at, so that it is
// stretched (FRZ-5).
[[nodiscard]] bool stretched_since_freezing(const Project& project, TrackId track);

// The files go into `media/frozen` in the Project's folder, under names that nothing has yet
// (FRZ-9). Throws std::invalid_argument for a track that freeze_refusal() refuses.
[[nodiscard]] FreezePlan freeze_plan(const Project& project, TrackId track,
                                     const FreezeSettings& settings);

} // namespace evenflow::engine
