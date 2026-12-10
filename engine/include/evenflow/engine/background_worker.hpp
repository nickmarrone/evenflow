// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace evenflow::engine {

// One background thread that runs tasks one after another, in the order they
// were posted: decoding and analysis that must never run on the audio thread
// (RT-1, AUD-3, AUD-4). Owned by the UI side.
//
// Tasks must not throw (one that does ends the program, as any thread's
// uncaught exception would) and must not wait for a later task. Destroying
// the worker drops the tasks not yet started and waits for the one running.
class BackgroundWorker {
public:
    BackgroundWorker();
    ~BackgroundWorker();
    BackgroundWorker(const BackgroundWorker&) = delete;
    BackgroundWorker& operator=(const BackgroundWorker&) = delete;
    BackgroundWorker(BackgroundWorker&&) = delete;
    BackgroundWorker& operator=(BackgroundWorker&&) = delete;

    // Queues `task`. Any thread except the audio thread (it locks and
    // allocates).
    void post(std::function<void()> task);

private:
    void run();

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> tasks_;
    bool stopping_ = false;
    std::thread thread_; // last, so everything above exists before it starts
};

} // namespace evenflow::engine
