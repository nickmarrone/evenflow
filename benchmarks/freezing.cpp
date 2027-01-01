// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-24: freezing the 64 tracks of PERF-4 takes less time than playing them, causes no
// dropout while the song plays, and brings its load below a third.

#include "benchmark.hpp"
#include "paced_playback.hpp"
#include "projects.hpp"

#include <evenflow/app/freezer.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <iomanip>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>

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

    // It plays as it is for a while, then while it is being frozen, and then frozen.
    const double listens = options.brief ? 0.1 : 10.0;
    const double settles = options.brief ? 0.1 : 3.0;
    Load before;
    Load after;
    std::optional<double> began;
    std::optional<double> ended;
    std::optional<app::ProjectEditor> editor;
    std::optional<app::Freezer> freezer;
    Pace pace;
    pace.seconds = options.brief ? 60.0 : 4.0 * lasts; // far more than it may take
    pace.done = [&](double at) { return ended && at > *ended + settles + listens; };
    Result result = play_timeline_on_time(
        project, std::to_string(tracks.size()) + " tracks that are frozen meanwhile", options,
        progress, 0.2,
        [&](engine::Engine& engine, double at) {
            const double load = engine.performance().cpu_load();
            if (!began) {
                if (at > settles) {
                    before.hear(load);
                }
                if (at < settles + listens) {
                    return;
                }
                editor.emplace(project, engine);
                freezer.emplace(*editor, engine);
                if (const std::string no = freezer->begin(tracks); !no.empty()) {
                    throw std::runtime_error("the tracks are not frozen: " + no);
                }
                began = at;
                return;
            }
            editor->poll();
            if (!ended) {
                if (const std::string said = freezer->poll(); !said.empty()) {
                    throw std::runtime_error("the tracks are not frozen: " + said);
                }
                if (!freezer->running()) {
                    ended = at;
                }
            } else if (at > *ended + settles) {
                after.hear(load);
            }
        },
        pace);
    if (!ended) {
        result.passed = false;
        result.measured += "; freezing had not ended (target: under " + std::to_string(lasts) + " s)";
        return result;
    }
    for (const engine::TrackId track : tracks) {
        if (!project.track(track).frozen) {
            throw std::runtime_error("a track is not frozen");
        }
    }
    const double took = *ended - *began;
    const double left = before.mean() > 0.0 ? after.mean() / before.mean() : 1.0;
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(1) << lasts << " s are frozen in " << took
             << " s (target: less than they last), and the load goes from " << 100.0 * before.mean()
             << " % to " << 100.0 * after.mean() << " %, " << 100.0 * left
             << " % of it (target: under a third); " << result.measured;
    return {.passed = result.passed && took < lasts && left < 1.0 / 3.0, .measured = measured.str()};
}

} // namespace evenflow::benchmark
