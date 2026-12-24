// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Files as they are after the computer started: on the disk, and not in the system's cache.

#include <evenflow/engine/background_worker.hpp>

#include <filesystem>

namespace evenflow::benchmark {

// Makes the next read of every file in `folder` come from the disk, as it does
// after the computer starts. Returns false where the system has no way to.
bool forget_cached_files(const std::filesystem::path& folder);

// How long the sound files in `folder` take to read, one after another.
double seconds_to_read(const std::filesystem::path& folder);

// Waits until `worker` has done everything asked of it so far.
void wait_for(engine::BackgroundWorker& worker);

} // namespace evenflow::benchmark
