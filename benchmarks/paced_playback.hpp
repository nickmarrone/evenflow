// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Playing a Project as a device would, at 48 kHz and 128 frames: a thread asks the engine
// for each block when it is due, and the engine's own dropout counter (RT-4) judges.

#include "benchmark.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <evenflow/engine/problem.hpp>

#include <cstddef>
#include <functional>
#include <string>

namespace evenflow::benchmark {

// How long it plays, and what is done to the engine before it gets the Project.
struct Pace {
    double seconds = 60.0;
    // Asked about every 100 ms with how many seconds it has played: true ends it before that.
    std::function<bool(double)> done{};
    std::function<void(engine::Engine&)> set_up{};
};

// Launches the first Scene and plays for a minute, or as `pace` has it; passed without a dropout and
// without the disk being too slow. `what` says
// what plays, and `prepared` how much of the work, from 0 to 1, was done before.
Result play_on_time(const engine::Project& project, const std::string& what,
                    const Options& options, JobProgress& progress, double prepared,
                    const std::function<void(engine::Engine&, double)>& meanwhile = {},
                    const Pace& pace = {});

// Plays the Timeline for as long instead. `meanwhile` is called about every 10 ms with how
// many seconds it has played.
Result play_timeline_on_time(const engine::Project& project, const std::string& what,
                             const Options& options, JobProgress& progress, double prepared,
                             const std::function<void(engine::Engine&, double)>& meanwhile,
                             const Pace& pace = {});

// Takes the engine's problems, and says how many are of this kind.
[[nodiscard]] std::size_t count_problems(engine::Engine& engine, engine::ProblemKind kind);

} // namespace evenflow::benchmark
