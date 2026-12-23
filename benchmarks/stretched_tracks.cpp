// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-1: 64 stereo Audio Tracks, each playing a clip stretched by Rubber Band, at 48 kHz
// and 128 frames, without dropouts. PERF-4: the same in 8 Groups, with a parametric EQ and a
// compressor on each track, and Sends from each to 4 Returns with a reverb or a delay. PERF-9:
// the tracks of PERF-1 on the Timeline, looped and located.

#include "benchmark.hpp"
#include "paced_playback.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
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

constexpr engine::Tick bar = 4 * engine::ticks_per_quarter_note;

// The loops from the start of the Timeline on, for `bars`.
engine::Project on_timeline(const WorkFolder& folder, const Options& options, engine::Tick bars,
                            JobProgress& progress)
{
    engine::Project project = project_in(folder);
    for (const engine::TrackId track :
         add_loops(project, folder, options.brief ? 4 : 64, progress)) {
        engine::TimelineClip placed = project.as_on_timeline(project.clip_at(track, 0));
        if (!placed.loops()) {
            throw std::runtime_error("the clip does not loop");
        }
        placed.length = bars * bar;
        (void)project.place_clip(track, std::move(placed), 0);
    }
    return project;
}

} // namespace

Result timeline_loop(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    engine::Project project = on_timeline(folder, options, 8, progress);
    project.set_loop_range({.start = 2 * bar, .end = 6 * bar});
    project.set_loops(true);
    engine::Tick last = 0;
    int rounds = 0;
    Result result = play_timeline_on_time(
        project, std::to_string(project.tracks().size()) + " tracks in a loop of 4 bars", options,
        progress, 0.2, [&](engine::Engine& engine, double) {
            const engine::Tick now = engine.transport().state().tick;
            rounds += now < last ? 1 : 0;
            last = now;
        });
    // A round is 8 s.
    if (!options.brief && rounds < 6) {
        throw std::runtime_error("the loop went round only " + std::to_string(rounds) + " times");
    }
    result.measured += "; went round " + std::to_string(rounds) + " times";
    return result;
}

Result timeline_locate(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    const engine::Project project = on_timeline(folder, options, 64, progress);
    const double every = options.brief ? 0.2 : 5.0;
    int located = 0;
    engine::Tick there = 0;
    Result result = play_timeline_on_time(
        project,
        std::to_string(project.tracks().size()) + " tracks with a locate every 5 s", options,
        progress, 0.2, [&](engine::Engine& engine, double at) {
            if (at < every * (located + 1)) {
                return;
            }
            const engine::Tick now = engine.transport().state().tick;
            // 5 s are 2.5 bars. A Debug build may not have gone there yet.
            if (!options.brief && located > 0 && (now < there || now > there + 3 * bar)) {
                throw std::runtime_error("the Transport did not go where it was sent");
            }
            // Between bars, to and fro, never to where it is.
            there = (located % 2 == 0 ? 40 : 5) * bar + (located * 7 % 16) * bar / 16;
            if (!engine.transport().locate(there)) {
                throw std::runtime_error("the engine took no locate");
            }
            ++located;
        });
    result.measured += "; " + std::to_string(located) + " locates";
    return result;
}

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
