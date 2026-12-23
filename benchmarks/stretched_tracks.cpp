// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-1: 64 stereo Audio Tracks, each playing a clip stretched by Rubber Band, at 48 kHz
// and 128 frames, without dropouts. PERF-4: the same in 8 Groups, with a parametric EQ and a
// compressor on each track, and Sends from each to 4 Returns with a reverb or a delay.

#include "benchmark.hpp"
#include "paced_playback.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>

#include <memory>
#include <string>
#include <vector>

namespace evenflow::benchmark {

namespace {

// Loops of 4 bars, every one at a tempo of its own, around the Project's 120 BPM; half of
// them at 44.1 kHz.
std::vector<engine::TrackId> add_loops(engine::Project& project, const WorkFolder& folder,
                                       std::size_t count, JobProgress& progress)
{
    std::vector<engine::TrackId> tracks;
    for (std::size_t t = 0; t < count; ++t) {
        const double bpm = 90.5 + static_cast<double>(t);
        const auto file = folder.path() / ("loop" + std::to_string(t) + ".wav");
        test::write_file(file, loop_file(t % 2 == 0 ? 48000 : 44100, bpm, 16,
                                         static_cast<unsigned>(t)));
        const engine::TrackId track = tracks.emplace_back(project.add_audio_track("Loop"));
        project.set_track_volume(track, -24.0);
        (void)project.import_audio_clip(track, 0, file, true);
        project.set_clip_stretch_mode(project.clip_at(track, 0), engine::StretchMode::high_quality);
        progress.update(0.2 * static_cast<double>(t) / static_cast<double>(count));
    }
    return tracks;
}

engine::Project project_in(const WorkFolder& folder)
{
    return engine::Project(
        folder.path() / "project", engine::Project::default_scene_count,
        {.cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache")});
}

} // namespace

Result stretched_tracks(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    engine::Project project = project_in(folder);
    const auto tracks = add_loops(project, folder, options.brief ? 4 : 64, progress);
    return play_on_time(project, std::to_string(tracks.size()) + " tracks", options, progress,
                        0.2);
}

Result grouped_mix(const Options& options, JobProgress& progress)
{
    using engine::EffectDevice;
    using engine::EffectKind;
    const WorkFolder folder(options.folder);
    engine::Project project = project_in(folder);
    std::vector<engine::TrackId> returns;
    for (const EffectKind effect :
         {EffectKind::reverb, EffectKind::delay, EffectKind::reverb, EffectKind::delay}) {
        returns.push_back(project.add_return("Return"));
        (void)project.add_device(returns.back(), EffectDevice::of(effect));
    }
    const auto tracks = add_loops(project, folder, options.brief ? 4 : 64, progress);
    const std::size_t in_a_group = options.brief ? 2 : 8;
    for (std::size_t t = 0; t < tracks.size(); ++t) {
        (void)project.add_device(tracks[t], working_eq());
        (void)project.add_device(tracks[t], working_compressor());
        for (const engine::TrackId to : returns) {
            project.set_send_level(tracks[t], to, -18.0);
        }
    }
    for (std::size_t first = 0; first < tracks.size(); first += in_a_group) {
        const auto begin = tracks.begin() + static_cast<std::ptrdiff_t>(first);
        (void)project.group_tracks({begin, begin + static_cast<std::ptrdiff_t>(in_a_group)},
                                   "Group");
    }
    return play_on_time(project,
                        std::to_string(tracks.size()) + " tracks in "
                            + std::to_string(tracks.size() / in_a_group)
                            + " Groups, with effects and Sends,",
                        options, progress, 0.2);
}

} // namespace evenflow::benchmark
