// SPDX-License-Identifier: AGPL-3.0-or-later

#include "paced_playback.hpp"

#include "paced_device.hpp"

#include <evenflow/engine/engine.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace evenflow::benchmark {

namespace {

// Where the song was when blocks were late, for finding out why.
class LatePlaces {
public:
    void look(engine::Engine& engine)
    {
        const std::uint64_t now = engine.performance().dropouts();
        if (now == seen_) {
            return;
        }
        const double beats = static_cast<double>(engine.transport().state().tick)
                             / static_cast<double>(engine::ticks_per_quarter_note);
        said_ << (seen_ == 0 ? "; late at beat " : ", ") << std::fixed << std::setprecision(2)
              << beats + 1.0;
        if (now - seen_ > 1) {
            said_ << " (" << now - seen_ << " blocks)";
        }
        seen_ = now;
    }
    [[nodiscard]] std::string told() const { return said_.str(); }

private:
    std::uint64_t seen_ = 0;
    std::ostringstream said_;
};

Result play(const engine::Project& project, bool launches, const std::string& what,
            const Options& options, JobProgress& progress, double prepared,
            const std::function<void(engine::Engine&, double)>& meanwhile, const Pace& pace)
{
    const engine::SceneId scene = project.scenes().front().id;
    engine::Engine engine;
    if (pace.set_up) {
        pace.set_up(engine);
    }
    engine.update(project);
    engine.transport().set_tempo(project.tempo());
    const PacedDevice device(engine);
    const std::size_t threads = engine.render_threads();
    if (!launches) {
        // What the Timeline has where it starts is got ready while it stands.
        std::this_thread::sleep_for(std::chrono::seconds(options.brief ? 0 : 1));
    }
    // Every clip at the next bar, as a Scene launched on stage starts them.
    if (!engine.transport().play()) {
        throw std::runtime_error("the engine did not start the transport");
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (launches && !engine.launch_scene(scene)) {
        throw std::runtime_error("the engine took no launch");
    }
    // A Debug build can take far longer than the bar lasts to render it.
    for (int wait = 0; wait < 6000 && !device.heard(); ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const double most = options.brief && !pace.done ? 0.5 : pace.seconds;
    double played = 0.0;
    double load = 0.0;
    double highest_load = 0.0;
    LatePlaces late;
    const auto start = Clock::now();
    for (double at = 0.0; at < most && !(pace.done && pace.done(at));
         at = std::chrono::duration<double>(Clock::now() - start).count()) {
        for (int n = 0; n < 10; ++n) {
            if (meanwhile) {
                meanwhile(engine, std::chrono::duration<double>(Clock::now() - start).count());
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            late.look(engine);
        }
        load = engine.performance().cpu_load();
        highest_load = std::max(highest_load, load);
        progress.update(prepared + (1.0 - prepared) * at / most);
        played = at;
    }
    const std::uint64_t dropouts = engine.performance().dropouts();
    const double ahead = engine.performance().load_ahead();
    const engine::BlockTiming slowest = engine.performance().slowest_block();
    const std::size_t slow_disk = count_problems(engine, engine::ProblemKind::slow_disk);
    if (!device.heard()) {
        throw std::runtime_error("the clips did not play");
    }

    std::ostringstream measured;
    measured << std::fixed << std::setprecision(1) << dropouts << " dropouts in " << played
             << " s of " << what << " on " << threads << " threads (target: none); load "
             << 100.0 * load << " %, at most " << 100.0 * highest_load << " %, "
             << 100.0 * ahead << " % ahead between blocks; slowest block "
             << std::setprecision(2) << device.slowest_ms() << " of "
             << 1000.0 * PacedDevice::block_frames / PacedDevice::sample_rate << " ms";
    measured << " (";
    const char* separator = "";
    for (const auto& [phase, name] :
         {std::pair{engine::BlockPhase::modulation, "modulation"},
          std::pair{engine::BlockPhase::tracks, "its own tracks"},
          std::pair{engine::BlockPhase::threads, "waiting for other threads"},
          std::pair{engine::BlockPhase::plugins, "plugins"},
          std::pair{engine::BlockPhase::main, "Main"},
          std::pair{engine::BlockPhase::rest, "the rest"}}) {
        measured << separator << name << ' ' << 1000.0 * slowest.in(phase);
        separator = ", ";
    }
    measured << ")";
    measured << device.told() << late.told();
    if (slow_disk > 0) {
        measured << "; the disk was too slow " << slow_disk << " times";
    }
    return {.passed = dropouts == 0 && slow_disk == 0, .measured = measured.str()};
}

} // namespace

std::size_t count_problems(engine::Engine& engine, engine::ProblemKind kind)
{
    std::size_t count = 0;
    while (const auto problem = engine.pop_problem()) {
        count += problem->kind == kind ? 1U : 0U;
    }
    return count;
}

Result play_on_time(const engine::Project& project, const std::string& what,
                    const Options& options, JobProgress& progress, double prepared,
                    const std::function<void(engine::Engine&, double)>& meanwhile,
                    const Pace& pace)
{
    return play(project, true, what, options, progress, prepared, meanwhile, pace);
}

Result play_timeline_on_time(const engine::Project& project, const std::string& what,
                             const Options& options, JobProgress& progress, double prepared,
                             const std::function<void(engine::Engine&, double)>& meanwhile,
                             const Pace& pace)
{
    return play(project, false, what, options, progress, prepared, meanwhile, pace);
}

} // namespace evenflow::benchmark
