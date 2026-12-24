// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-18: 64 tracks with clips in Slices cost less than the same in Smooth.

#include "benchmark.hpp"
#include "cost.hpp"
#include "disk_files.hpp"
#include "projects.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>

#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>

namespace evenflow::benchmark {

Result slices(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    const auto worker = std::make_shared<engine::BackgroundWorker>();
    engine::Project project(
        folder.path() / "project", engine::Project::default_scene_count,
        {.cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache"),
         .worker = worker});
    const auto tracks = add_loops(project, folder, options.brief ? 4 : 64, progress);
    wait_for(*worker); // for the transients
    Player smooth(project);
    for (const engine::TrackId track : tracks) {
        project.set_clip_stretch_mode(project.clip_at(track, 0), engine::StretchMode::slices);
    }
    Player sliced(project);
    // Sums, not single blocks: the steps of a stretch come only every few of them. Of several
    // rounds the fastest was disturbed least.
    const int blocks = options.brief ? 10 : 1500; // 4 s
    const int rounds = options.brief ? 1 : 5;
    const auto cost = [&](Player& player) {
        double seconds = 0.0;
        for (int n = 0; n < blocks; ++n) {
            seconds += player.time_block();
        }
        return 100.0 * seconds / (blocks * static_cast<double>(block_frames) / sample_rate);
    };
    double in_smooth = std::numeric_limits<double>::max();
    double in_slices = std::numeric_limits<double>::max();
    for (int round = 0; round < rounds; ++round) {
        in_smooth = std::min(in_smooth, cost(smooth));
        in_slices = std::min(in_slices, cost(sliced));
        progress.update(0.2 + 0.8 * (round + 1) / rounds);
    }
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(1) << in_slices << " % of one core for "
             << tracks.size() << " tracks in Slices, " << in_smooth
             << " % in Smooth (target: less than in Smooth)";
    return {.passed = in_slices < in_smooth, .measured = measured.str()};
}

} // namespace evenflow::benchmark
