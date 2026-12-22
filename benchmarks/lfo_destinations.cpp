// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-2: an LFO driving 256 Destinations at audio rate costs less than 5 % of
// one core. The same Project plays with the LFO and without it, in turns, on
// one thread; the LFO's cost is the difference, its effect on the mix
// included. The Destinations are track volumes, the dearest kind: each
// follows the fader's curve sample by sample (MIX-8).

#include "benchmark.hpp"
#include "cost.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project.hpp>

#include <iomanip>
#include <memory>
#include <sstream>

namespace evenflow::benchmark {

namespace {

constexpr std::size_t target_count = 256; // PERF-2

} // namespace

Result lfo_destinations(const Options& options, JobProgress& progress)
{
    const std::size_t destination_count = options.brief ? 16 : target_count;
    const WorkFolder folder(options.folder);
    engine::Project project(
        folder.path() / "project", engine::Project::default_scene_count,
        {.cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache")});
    project.set_launch_quantization(engine::LaunchQuantization::none());
    const auto file = folder.path() / "loop.wav";
    const int beats = options.brief ? 4 : 240; // longer than the benchmark plays
    test::write_file(file, loop_file(48000, 120.0, beats, 0));
    std::vector<engine::TrackId> tracks;
    for (std::size_t t = 0; t < destination_count; ++t) {
        tracks.push_back(project.add_audio_track("Loop"));
        project.set_track_volume(tracks.back(), -30.0);
        (void)project.import_audio_clip(tracks.back(), 0, file);
    }
    Player without(project);
    const engine::ModulatorId lfo = project.add_lfo();
    project.set_lfo_rate(lfo, 5.0);
    for (const engine::TrackId track : tracks) {
        (void)project.add_offset(lfo, engine::TrackVolumeDestination{track}, 0.2);
    }
    Player with(project);

    const Cost cost = compare(without, with, options.brief ? 20 : 20000,
                              [&](double done) { progress.update(done); });
    if (!with.engine.modulated(engine::TrackVolumeDestination{tracks.back()})) {
        throw std::runtime_error("the LFO does not move the volumes");
    }

    std::ostringstream measured;
    measured << std::fixed << std::setprecision(2) << cost.more << " % of one core for "
             << destination_count << " track volumes (target: under 5 %); the tracks alone take "
             << cost.base << " %";
    return {.passed = cost.more < 5.0, .measured = measured.str()};
}

} // namespace evenflow::benchmark
