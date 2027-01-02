// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/background_render.hpp>

#include <exception>
#include <stdexcept>
#include <utility>

namespace evenflow::app {

BackgroundRender::BackgroundRender(ProjectEditor& editor, engine::Engine& engine)
    : editor_(editor), queue_(engine)
{
}

std::string BackgroundRender::begin(Work work)
{
    if (running_) {
        throw std::logic_error("BackgroundRender: one at a time");
    }
    work_ = std::move(work);
    running_ = true;
    if (work_.jobs.empty()) {
        return put();
    }
    if (std::string refused = queue_.begin(std::exchange(work_.jobs, {})); !refused.empty()) {
        cancel();
        return refused;
    }
    return {};
}

void BackgroundRender::cancel()
{
    queue_.cancel();
    work_ = {};
    running_ = false;
}

std::string BackgroundRender::poll()
{
    if (!running_) {
        return {};
    }
    if (!work_.still_so()) {
        std::string said = std::move(work_.edited);
        cancel();
        return said;
    }
    switch (queue_.poll()) {
    case RenderQueue::State::rendering: return {};
    case RenderQueue::State::failed: {
        std::string said = work_.failed + queue_.failure();
        cancel();
        return said;
    }
    case RenderQueue::State::done: break;
    }
    return put();
}

std::string BackgroundRender::put()
{
    std::string refused;
    try {
        refused = editor_.edit(work_.name, work_.put);
    } catch (const std::exception& error) {
        refused = work_.failed + error.what();
    }
    if (!refused.empty()) {
        cancel();
        return refused;
    }
    queue_.take(); // the files are in use now
    const std::function<void()> done = std::move(work_.done);
    work_ = {};
    running_ = false;
    if (done) {
        done();
    }
    return {};
}

} // namespace evenflow::app
