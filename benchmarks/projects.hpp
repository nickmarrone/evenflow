// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Projects that more than one benchmark plays.

#include "benchmark.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <cstddef>
#include <filesystem>
#include <vector>

namespace evenflow::benchmark {

inline constexpr engine::Tick bar = 4 * engine::ticks_per_quarter_note;

[[nodiscard]] engine::Project project_in(const WorkFolder& folder);

// Audio Tracks with a stretched loop of 4 bars in the first Slot, every one at a tempo of its
// own, around the Project's 120 BPM; half of them at 44.1 kHz.
std::vector<engine::TrackId> add_loops(engine::Project& project, const WorkFolder& folder,
                                       std::size_t count, JobProgress& progress);
// The same in 8 Groups, with a parametric EQ and a compressor on each track, and Sends from
// each to 4 Returns with a reverb or a delay (PERF-4).
std::vector<engine::TrackId> add_grouped_loops(engine::Project& project, const WorkFolder& folder,
                                               const Options& options, JobProgress& progress,
                                               std::size_t count = 64);
// Saves the Projects of PERF-1 and PERF-4 in new folders in `folder`, for with_window.py.
void write_projects(const std::filesystem::path& folder, const Options& options,
                    JobProgress& progress);
// Places each track's first Slot on the Timeline, from the start on, for `bars`.
void lay_out(engine::Project& project, const std::vector<engine::TrackId>& tracks,
             engine::Tick bars);

// 64 Audio Tracks with 2000 stretched clips of a bar each on the Timeline, one after another,
// and four lanes for each track: volume and pan, which move all the time, and two Sends, which
// stay. The lanes have `points` together at the least.
struct Song {
    std::vector<engine::TrackId> tracks;
    std::vector<engine::ClipId> clips;
    engine::Tick bars = 0;
    std::size_t points = 0;
};
Song add_song(engine::Project& project, const WorkFolder& folder, std::size_t points,
              const Options& options, JobProgress& progress);

} // namespace evenflow::benchmark
