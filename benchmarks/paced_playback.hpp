// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Playing a Project as a device would, at 48 kHz and 128 frames: a thread asks the engine
// for each block when it is due, and the engine's own dropout counter (RT-4) judges.

#include "benchmark.hpp"

#include <evenflow/engine/project.hpp>

#include <string>

namespace evenflow::benchmark {

// Launches the first Scene and plays for a minute; passed without a dropout. `what` says
// what plays, and `prepared` how much of the work, from 0 to 1, was done before.
Result play_on_time(const engine::Project& project, const std::string& what,
                    const Options& options, JobProgress& progress, double prepared);

} // namespace evenflow::benchmark
