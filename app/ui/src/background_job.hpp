// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>

namespace evenflow::app {

// One piece of work at a time on a thread of its own, for the UI thread, which alone calls it.
// The work touches nothing but what it is given, and what it returns is taken with take(), so
// nothing of it runs on the UI thread, or after this is gone. Destroying it asks the work to
// stop, and waits until it has.
template <class Result>
class BackgroundJob {
public:
    BackgroundJob() = default;
    ~BackgroundJob()
    {
        cancel();
        join();
    }
    BackgroundJob(const BackgroundJob&) = delete;
    BackgroundJob& operator=(const BackgroundJob&) = delete;
    BackgroundJob(BackgroundJob&&) = delete;
    BackgroundJob& operator=(BackgroundJob&&) = delete;

    // Runs `work`, which never throws, with the flag that asks it to stop. Without a thread to
    // be had, `failed` is the result. Does nothing while busy().
    template <class Work>
    void start(Work work, Result failed)
    {
        if (busy()) {
            return;
        }
        join();
        state_->cancel = false;
        state_->finished = false;
        state_->running = true;
        try {
            // The thread holds the state itself, so it needs nothing of this.
            thread_ = std::thread([state = state_, work = std::move(work)]() mutable {
                state->finish(work(state->cancel));
            });
        } catch (const std::system_error&) {
            state_->finish(std::move(failed));
        }
    }
    void cancel() noexcept { state_->cancel = true; }
    // Whether it works, or has finished and its result is not taken yet.
    [[nodiscard]] bool busy() const noexcept { return state_->running; }
    // The result once finished, once.
    [[nodiscard]] std::optional<Result> take()
    {
        if (!state_->finished) {
            return std::nullopt;
        }
        std::optional<Result> result;
        {
            const std::lock_guard lock(state_->mutex);
            result = std::exchange(state_->result, std::nullopt);
        }
        if (result) {
            join();
            state_->running = false;
        }
        return result;
    }

private:
    struct State {
        std::atomic<bool> cancel{false};
        // Set last, once the result is in place.
        std::atomic<bool> finished{false};
        std::atomic<bool> running{false};
        std::mutex mutex;
        std::optional<Result> result;

        void finish(Result done)
        {
            {
                const std::lock_guard lock(mutex);
                result = std::move(done);
            }
            finished = true;
        }
    };

    void join()
    {
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    std::shared_ptr<State> state_ = std::make_shared<State>();
    std::thread thread_;
};

} // namespace evenflow::app
