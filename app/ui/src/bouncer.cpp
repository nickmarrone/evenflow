// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/bouncer.hpp>

#include <evenflow/engine/engine.hpp>

#include <algorithm>
#include <exception>
#include <utility>

namespace evenflow::app {

Bouncer::Bouncer(ProjectEditor& editor, engine::Engine& engine)
    : editor_(editor), project_(editor.project()), engine_(engine), queue_(engine)
{
}

std::string Bouncer::begin(const engine::BounceChoice& choice, engine::BounceSettings settings)
{
    if (running()) {
        return "Clips are being bounced already.";
    }
    if (editor_.holds_back()) {
        return EditLock::message;
    }
    if (std::string refused = engine::bounce_refusal(project_, choice, settings);
        !refused.empty()) {
        return refused;
    }
    settings.sample_rate = engine_.prepared() ? engine_.device_rate() : 48'000;
    settings.block_frames = engine_.device_block_frames();
    std::vector<engine::BouncedPart> parts;
    std::vector<engine::TrackId> tracks; // that they are on
    std::vector<RenderQueue::Job> jobs;
    for (engine::BounceJob& job : engine::bounce_plan(project_, choice, settings)) {
        const engine::TrackId track = job.part.span.track;
        if (std::ranges::count(tracks, track) == 0) {
            tracks.push_back(track);
        }
        parts.push_back(std::move(job.part));
        jobs.push_back({.project = std::move(job.project),
                        .settings = std::move(job.settings),
                        .track = track});
    }
    if (std::string refused = queue_.begin(std::move(jobs)); !refused.empty()) {
        return refused;
    }
    settings_ = settings;
    parts_ = std::move(parts);
    using engine::RenderedFrom;
    was_ = RenderedFrom(project_, std::move(tracks),
                        settings.tap == engine::BounceTap::after_strip
                            ? RenderedFrom::Tap::after_strip
                            : RenderedFrom::Tap::before_strip);
    made_.clear();
    return {};
}

void Bouncer::cancel()
{
    queue_.cancel();
    parts_.clear();
}

bool Bouncer::changed() const
{
    return !was_.same_in(project_);
}

std::string Bouncer::failed(const std::string& why)
{
    cancel();
    return "The clips could not be bounced: " + why;
}

std::string Bouncer::poll()
{
    if (!running()) {
        return {};
    }
    if (changed()) {
        cancel();
        return "The clips were edited meanwhile, and are not bounced.";
    }
    switch (queue_.poll()) {
    case RenderQueue::State::rendering: return {};
    case RenderQueue::State::failed: return failed(queue_.failure());
    case RenderQueue::State::done: break;
    }
    std::string refused;
    try {
        refused = editor_.edit(
            "Bounce", [&] { made_ = engine::put_bounced(project_, parts_, settings_); });
    } catch (const std::exception& error) {
        return failed(error.what());
    }
    if (!refused.empty()) {
        cancel();
        return refused;
    }
    queue_.take();
    parts_.clear();
    return {};
}

} // namespace evenflow::app
