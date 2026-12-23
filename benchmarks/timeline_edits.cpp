// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-10: with 64 tracks, 2000 clips on the Timeline and 100 000 points, an edit of one clip or
// point is with the engine in under 50 ms, and adds less than 100 kB to the undo history.
// PERF-11: the Project of PERF-4 on the Timeline is exported 1.2 times as fast as it plays.

#include "projects.hpp"

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace evenflow::benchmark {

namespace {

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point begin)
{
    return std::chrono::duration<double>(Clock::now() - begin).count();
}

// What the program has allocated, or 0 where that is not known.
double allocated_kb()
{
#if defined(__GLIBC__)
    const auto now = mallinfo2();
    return static_cast<double>(now.uordblks + now.hblkhd) / 1000.0;
#else
    return 0.0;
#endif
}

// Edits of one clip or one point, each somewhere else.
class Edits {
public:
    Edits(engine::Project& project, const Song& song) : project_(project), song_(song) {}

    // Moves the last clip of a track a little further, which leaves the others as they are.
    void clip(std::size_t n)
    {
        const std::size_t in_a_track = song_.clips.size() / song_.tracks.size();
        const std::size_t track = n * 7 % song_.tracks.size();
        const engine::ClipId clip = song_.clips[(track + 1) * in_a_track - 1];
        project_.move_clips({{.clip = clip,
                              .track = song_.tracks[track],
                              .position = song_.bars * bar + static_cast<engine::Tick>(n) * 960}});
    }
    void point(std::size_t n)
    {
        const engine::TrackVolumeDestination to{song_.tracks[n * 11 % song_.tracks.size()]};
        engine::AutomationPoints points = project_.lane(to)->points();
        points.at(n * 13 % points.size()).value = -40.0 - static_cast<double>(n) * 0.01;
        project_.set_automation(to, std::move(points));
    }

private:
    engine::Project& project_;
    const Song& song_;
};

} // namespace

Result timeline_edits(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    engine::Project project = project_in(folder);
    const Song song = add_song(project, folder, options.brief ? 1000 : 100'000, options, progress);
    const std::size_t count = options.brief ? 2 : 100;
    Edits edits(project, song);

    double clip_ms = 0.0;
    double point_ms = 0.0;
    {
        engine::Engine engine;
        engine::OfflineRenderer device(engine, {.sample_rate = 48000.0, .max_block_frames = 128});
        engine.update(project);
        (void)device.render(128);
        app::ProjectEditor editor(project, engine);
        const auto time = [&](const char* name, const std::function<void()>& edit) {
            const auto begin = Clock::now();
            editor.edit(name, edit);
            const double took = 1000.0 * seconds_since(begin);
            (void)device.render(128); // takes the new graph
            return took;
        };
        for (std::size_t n = 0; n < count; ++n) {
            clip_ms = std::max(clip_ms, time("Move Clip", [&] { edits.clip(n); }));
            point_ms = std::max(point_ms, time("Move Point", [&] { edits.point(n); }));
            progress.update(0.2 + 0.6 * static_cast<double>(n) / static_cast<double>(count));
        }
    }
    // The history by itself, as the engine takes memory of its own.
    double most_kb = 0.0;
    double least_kb = 1.0e9;
    {
        app::UndoHistory history(project);
        for (std::size_t n = 0; n < 2 * count; ++n) {
            const double before = allocated_kb();
            if (n % 2 == 0) {
                edits.clip(count + n);
            } else {
                edits.point(count + n);
            }
            history.record("Edit");
            const double kb = allocated_kb() - before;
            most_kb = std::max(most_kb, kb);
            least_kb = std::min(least_kb, kb);
        }
    }
    progress.update(1.0);

    std::ostringstream measured;
    measured << std::fixed << std::setprecision(1) << "with " << song.tracks.size() << " tracks, "
             << song.clips.size() << " clips and " << song.points
             << " points a clip's move is with the engine in at most " << clip_ms
             << " ms, a point's in " << point_ms << " ms (target: under 50), and a step takes "
             << least_kb << " to " << most_kb << " kB (target: under 100)";
    return {.passed = clip_ms < 50.0 && point_ms < 50.0 && most_kb < 100.0,
            .measured = measured.str()};
}

Result timeline_export(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    engine::Project project = project_in(folder);
    const engine::Tick bars = options.brief ? 1 : 32;
    lay_out(project, add_grouped_loops(project, folder, options, progress), bars);
    const double lasts = static_cast<double>(bars) * 4.0 * 60.0 / project.tempo().bpm();

    engine::ExportSettings settings;
    settings.files.push_back({.path = folder.path() / "song.wav"});
    settings.to = bars * bar;
    const auto begin = Clock::now();
    engine::TimelineExport exported(std::move(project), std::move(settings));
    while (exported.running()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        progress.update(0.2 + 0.8 * exported.progress());
    }
    const double took = seconds_since(begin);
    if (exported.state() != engine::TimelineExport::State::done
        || exported.written().front().peak <= 0.0F) {
        throw std::runtime_error("the export failed: " + exported.failure());
    }
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(2) << lasts << " s are exported in " << took
             << " s, " << lasts / took << " times as fast as they play (target: at least 1.2)";
    return {.passed = lasts / took >= 1.2, .measured = measured.str()};
}

} // namespace evenflow::benchmark
