// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/background_worker.hpp>

#include <future>
#include <memory>

namespace evenflow::test {

// Waits until `worker` has finished every task posted so far.
//
// A Project reads each media file it loads again on its worker, for the
// overview. Windows does not delete a file that is open, so a test that
// deletes one gives its Projects a worker and calls this first.
inline void finish_tasks(engine::BackgroundWorker& worker)
{
    // Shared, as the waiting thread may go on before set_value() has returned.
    const auto done = std::make_shared<std::promise<void>>();
    worker.post([done] { done->set_value(); });
    done->get_future().wait();
}

} // namespace evenflow::test
