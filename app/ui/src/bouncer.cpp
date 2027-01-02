// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/bouncer.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/rendered_from.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

Bouncer::Bouncer(ProjectEditor& editor, engine::Engine& engine)
    : editor_(editor), project_(editor.project()), engine_(engine), render_(editor, engine)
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
    using engine::RenderedFrom;
    const auto tap = settings.tap == engine::BounceTap::after_strip
                         ? RenderedFrom::Tap::after_strip
                         : RenderedFrom::Tap::before_strip;
    made_.clear();
    return render_.begin(
        {.name = "Bounce",
         .jobs = std::move(jobs),
         .still_so = [this, was = RenderedFrom(project_, std::move(tracks), tap)] {
             return was.same_in(project_);
         },
         .put = [this, parts = std::move(parts),
                 settings] { made_ = engine::put_bounced(project_, parts, settings); },
         .done = {},
         .edited = "The clips were edited meanwhile, and are not bounced.",
         .failed = "The clips could not be bounced: "});
}

} // namespace evenflow::app
