// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-2: an LFO driving 256 Destinations at audio rate costs less than 5 % of
// one core. The same Project plays with the LFO and without it, in turns, on
// one thread; the LFO's cost is the difference, its effect on the mix
// included. The Destinations are track volumes, the dearest kind: each
// follows the fader's curve sample by sample (MIX-8).

#include "benchmark.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <memory>
#include <sstream>

namespace evenflow::benchmark {

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t target_count = 256; // PERF-2
constexpr double sample_rate = 48000.0;
constexpr std::size_t block_frames = 128;

// An engine playing `project`'s first Scene on one thread.
struct Player {
    explicit Player(const engine::Project& project)
    {
        engine.set_render_threads(1);
        engine.update(project);
        renderer = std::make_unique<engine::OfflineRenderer>(
            engine, engine::AudioFormat{.sample_rate = sample_rate,
                                        .max_block_frames = block_frames,
                                        .output_channels = 2});
        if (!engine.launch_scene(project.scenes().front().id)) {
            throw std::runtime_error("the engine took no launch");
        }
        (void)renderer->render(64 * block_frames); // the launch's fades
    }

    // Seconds one block takes.
    double time_block()
    {
        const auto begin = Clock::now();
        (void)renderer->render(block_frames);
        return std::chrono::duration<double>(Clock::now() - begin).count();
    }

    engine::Engine engine;
    std::unique_ptr<engine::OfflineRenderer> renderer;
};

double median(std::vector<double> values)
{
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::ranges::nth_element(values, middle);
    return *middle;
}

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

    const std::size_t rounds = options.brief ? 20 : 20000;
    std::vector<double> seconds_without;
    std::vector<double> seconds_with;
    for (std::size_t round = 0; round < rounds; ++round) {
        seconds_without.push_back(without.time_block());
        seconds_with.push_back(with.time_block());
        progress.update(static_cast<double>(round) / static_cast<double>(rounds));
    }
    if (!with.engine.modulated(engine::TrackVolumeDestination{tracks.back()})) {
        throw std::runtime_error("the LFO does not move the volumes");
    }

    const double block_seconds = static_cast<double>(block_frames) / sample_rate;
    const double base = 100.0 * median(std::move(seconds_without)) / block_seconds;
    const double cost = 100.0 * median(std::move(seconds_with)) / block_seconds - base;
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(2) << cost << " % of one core for "
             << destination_count << " track volumes (target: under 5 %); the tracks alone take "
             << base << " %";
    return {.passed = cost < 5.0, .measured = measured.str()};
}

} // namespace evenflow::benchmark
