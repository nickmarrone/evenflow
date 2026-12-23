// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-1: 64 stereo Audio Tracks, each playing a clip stretched by Rubber Band, at 48 kHz
// and 128 frames, without dropouts. PERF-4: the same in 8 Groups, with a parametric EQ and a
// compressor on each track, and Sends from each to 4 Returns with a reverb or a delay. PERF-9:
// the tracks of PERF-1 on the Timeline, looped and located. PERF-8: 2000 clips on the Timeline,
// with automation and ramps of the tempo.

#include "benchmark.hpp"
#include "paced_playback.hpp"
#include "projects.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <stdexcept>
#include <string>

namespace evenflow::benchmark {

namespace {

// The loops from the start of the Timeline on, for `bars`.
engine::Project on_timeline(const WorkFolder& folder, const Options& options, engine::Tick bars,
                            JobProgress& progress)
{
    engine::Project project = project_in(folder);
    lay_out(project, add_loops(project, folder, options.brief ? 4 : 64, progress), bars);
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
    const WorkFolder folder(options.folder);
    engine::Project project = project_in(folder);
    const auto tracks = add_grouped_loops(project, folder, options, progress);
    return play_on_time(project,
                        std::to_string(tracks.size())
                            + " tracks in Groups, with effects and Sends,",
                        options, progress, 0.2);
}

Result timeline_song(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    engine::Project project = project_in(folder);
    // A point every half bar.
    const Song song = add_song(project, folder, options.brief ? 100 : 64 * 4 * 64, options, progress);
    using engine::Tempo;
    project.set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0), .ramps = true},
                               {.tick = 8 * bar, .tempo = Tempo::from_bpm(132.0), .ramps = true},
                               {.tick = 16 * bar, .tempo = Tempo::from_bpm(110.0), .ramps = true},
                               {.tick = 24 * bar, .tempo = Tempo::from_bpm(126.0), .ramps = true},
                               {.tick = 32 * bar, .tempo = Tempo::from_bpm(120.0)}});
    return play_timeline_on_time(project,
                                 std::to_string(song.tracks.size()) + " tracks with "
                                     + std::to_string(song.clips.size())
                                     + " clips, four lanes each and ramps of the tempo",
                                 options, progress, 0.2, {});
}

} // namespace evenflow::benchmark
