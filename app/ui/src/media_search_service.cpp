// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/media_search_service.hpp>

#include <atomic>
#include <exception>
#include <mutex>
#include <system_error>
#include <utility>

namespace evenflow::app {

struct MediaSearchService::State {
    std::atomic<bool> cancel{false};
    // Set last, once the outcome is in place.
    std::atomic<bool> finished{false};
    std::atomic<bool> running{false};
    std::mutex mutex;
    std::optional<MediaSearchOutcome> outcome;
};

namespace {

// The whole of the thread's work. Never throws.
MediaSearchOutcome run_search(MediaSearchSetup setup, const std::atomic<bool>& cancel) noexcept
{
    MediaSearchOutcome outcome;
    try {
        outcome.result = engine::search_media(setup.folders, setup.wanted, &cancel, setup.limits);
        outcome.wanted = std::move(setup.wanted);
    } catch (const std::exception& problem) {
        outcome.error = std::string("The search for the files failed: ") + problem.what();
    } catch (...) {
        outcome.error = "The search for the files failed";
    }
    return outcome;
}

} // namespace

MediaSearchService::MediaSearchService() : state_(std::make_shared<State>()) {}

MediaSearchService::~MediaSearchService()
{
    cancel();
    join();
}

void MediaSearchService::join()
{
    if (thread_.joinable()) {
        thread_.join();
    }
}

void MediaSearchService::start(MediaSearchSetup setup)
{
    if (busy()) {
        return;
    }
    join();
    state_->cancel = false;
    state_->finished = false;
    state_->running = true;
    try {
        thread_ = std::thread([state = state_, setup = std::move(setup)]() mutable {
            MediaSearchOutcome outcome = run_search(std::move(setup), state->cancel);
            {
                const std::lock_guard lock(state->mutex);
                state->outcome = std::move(outcome);
            }
            state->finished = true;
        });
    } catch (const std::system_error&) {
        // No thread to be had: the search reports it as it would any failure.
        {
            const std::lock_guard lock(state_->mutex);
            state_->outcome = MediaSearchOutcome{.wanted = {}, .result = {},
                                                 .error = "The search for the files could not start"};
        }
        state_->finished = true;
    }
}

void MediaSearchService::cancel() noexcept
{
    state_->cancel = true;
}

bool MediaSearchService::busy() const noexcept
{
    return state_->running;
}

std::optional<MediaSearchOutcome> MediaSearchService::take_result()
{
    if (!state_->finished) {
        return std::nullopt;
    }
    std::optional<MediaSearchOutcome> outcome;
    {
        const std::lock_guard lock(state_->mutex);
        outcome = std::exchange(state_->outcome, std::nullopt);
    }
    if (outcome) {
        join();
        state_->running = false;
    }
    return outcome;
}

} // namespace evenflow::app
