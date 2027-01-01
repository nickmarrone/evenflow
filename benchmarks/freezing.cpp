// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-24: freezing the 64 tracks of PERF-4 takes less time than playing them while nothing plays,
// causes no dropout while the song does, and brings its load below a third.

#include "benchmark.hpp"
#include "paced_playback.hpp"
#include "projects.hpp"

#include <evenflow/app/freezer.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <chrono>
#include <iomanip>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace evenflow::benchmark {

namespace {

// The mean of the load for a while.
class Load {
public:
    void hear(double load)
    {
        sum_ += load;
        ++count_;
    }
    [[nodiscard]] double mean() const { return count_ == 0 ? 0.0 : sum_ / count_; }

private:
    double sum_ = 0.0;
    int count_ = 0;
};

} // namespace

Result freezing(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    engine::Project project = project_in(folder);
    const auto tracks = add_grouped_loops(project, folder, options, progress);
    const engine::Tick bars = options.brief ? 1 : 32;
    lay_out(project, tracks, bars);
    project.set_loop_range({.start = 0, .end = bars * bar});
    project.set_loops(true);
    const double lasts = static_cast<double>(bars) * 4.0 * 60.0 / project.tempo().bpm();

    // First while nothing plays, for how long it takes.
    const engine::Project thawed = project;
    double took = 0.0;
    {
        engine::Engine rests;
        app::ProjectEditor editor(project, rests);
        app::Freezer freezer(editor, rests);
        const auto began = std::chrono::steady_clock::now();
        if (const std::string no = freezer.begin(tracks); !no.empty()) {
            throw std::runtime_error("the tracks are not frozen: " + no);
        }
        while (freezer.running()) {
            progress.update(0.2 + 0.2 * freezer.progress());
            if (const std::string said = freezer.poll(); !said.empty()) {
                throw std::runtime_error("the tracks are not frozen: " + said);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10)); // as the window asks
        }
        took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    }
    for (const engine::TrackId track : tracks) {
        if (!project.track(track).frozen) {
            throw std::runtime_error("a track is not frozen");
        }
    }

    // Then while the song plays as it is, until it has gone round or they are frozen again.
    const double settles = options.brief ? 0.1 : 3.0;
    Load before;
    engine::Project plays = thawed;
    std::optional<app::ProjectEditor> editor;
    std::optional<app::Freezer> freezer;
    Pace pace;
    pace.seconds = options.brief ? 0.5 : lasts;
    const Result beside = play_timeline_on_time(
        plays, std::to_string(tracks.size()) + " tracks that are frozen meanwhile", options, progress,
        0.4,
        [&](engine::Engine& engine, double at) {
            if (!freezer) {
                if (at < 2.0 * settles) {
                    if (at > settles) {
                        before.hear(engine.performance().cpu_load());
                    }
                    return;
                }
                editor.emplace(plays, engine);
                freezer.emplace(*editor, engine);
                if (const std::string no = freezer->begin(tracks); !no.empty()) {
                    throw std::runtime_error("the tracks are not frozen: " + no);
                }
            }
            editor->poll();
            if (const std::string said = freezer->poll(); !said.empty()) {
                throw std::runtime_error("the tracks are not frozen: " + said);
            }
        },
        pace);
    if (freezer) {
        freezer->cancel();
    }

    Load after;
    pace.seconds = options.brief ? 0.3 : 13.0;
    const Result frozen = play_timeline_on_time(
        project, "the same, frozen", options, progress, 0.8,
        [&](engine::Engine& engine, double at) {
            if (at > settles) {
                after.hear(engine.performance().cpu_load());
            }
        },
        pace);

    const double left = before.mean() > 0.0 ? after.mean() / before.mean() : 1.0;
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(1) << lasts << " s are frozen in " << took
             << " s while nothing plays (target: less than they last), and the load goes from "
             << 100.0 * before.mean() << " % to " << 100.0 * after.mean() << " %, " << 100.0 * left
             << " % of it (target: under a third); " << beside.measured << "; " << frozen.measured;
    return {.passed = beside.passed && frozen.passed && took < lasts && left < 1.0 / 3.0,
            .measured = measured.str()};
}

} // namespace evenflow::benchmark
