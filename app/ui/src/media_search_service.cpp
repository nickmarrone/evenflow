// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/media_search_service.hpp>

#include "background_job.hpp"

#include <atomic>
#include <exception>
#include <memory>
#include <utility>

namespace evenflow::app {

struct MediaSearchService::Job {
    BackgroundJob<MediaSearchOutcome> job;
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

MediaSearchService::MediaSearchService() : job_(std::make_unique<Job>()) {}

MediaSearchService::~MediaSearchService() = default;

void MediaSearchService::start(MediaSearchSetup setup)
{
    job_->job.start(
        [setup = std::move(setup)](const std::atomic<bool>& cancel) mutable {
            return run_search(std::move(setup), cancel);
        },
        {.wanted = {}, .result = {}, .error = "The search for the files could not start"});
}

void MediaSearchService::cancel() noexcept
{
    job_->job.cancel();
}

bool MediaSearchService::busy() const noexcept
{
    return job_->job.busy();
}

std::optional<MediaSearchOutcome> MediaSearchService::take_result()
{
    return job_->job.take();
}

} // namespace evenflow::app
