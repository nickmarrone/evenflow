// SPDX-License-Identifier: AGPL-3.0-or-later

#pragma once

#include <evenflow/engine/timeline_export.hpp>

#include <chrono>
#include <thread>

namespace evenflow::test {

// Until it is done, or has failed.
inline void wait_for(const engine::TimelineExport& made)
{
    while (made.running()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

} // namespace evenflow::test
