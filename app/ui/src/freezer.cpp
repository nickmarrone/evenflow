// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/freezer.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/rendered_from.hpp>

#include <algorithm>
#include <filesystem>
#include <utility>

namespace evenflow::app {

using engine::Track;
using engine::TrackId;

Freezer::Freezer(ProjectEditor& editor, engine::Engine& engine)
    : editor_(editor), project_(editor.project()), engine_(engine), render_(editor, engine)
{
}

std::vector<TrackId> Freezer::with_clips(const std::vector<TrackId>& tracks) const
{
    std::vector<TrackId> found;
    std::vector<TrackId> inside = tracks; // and the Groups that are in them, which come later
    for (const Track& track : project_.tracks()) {
        if (std::ranges::count(inside, track.id) == 0
            && (!track.group || std::ranges::count(inside, *track.group) == 0)) {
            continue;
        }
        inside.push_back(track.id);
        if (track.kind == engine::TrackKind::audio || track.kind == engine::TrackKind::midi) {
            found.push_back(track.id);
        }
    }
    return found;
}

std::string Freezer::begin(const std::vector<TrackId>& tracks)
{
    if (running()) {
        return "Tracks are being frozen already.";
    }
    if (editor_.holds_back()) {
        return EditLock::message;
    }
    const std::vector<TrackId> all = with_clips(tracks);
    // In a Group, those that make no sound are passed over.
    const bool one = all.size() == 1;
    std::vector<Part> parts;
    std::vector<RenderQueue::Job> jobs;
    std::vector<std::filesystem::path> files;
    engine::Project from = project_;
    for (const TrackId id : all) {
        if (from.track(id).frozen) {
            from.unfreeze(id);
        }
        if (const std::string refused = engine::freeze_refusal(from, id); !refused.empty()) {
            if (one) {
                return refused;
            }
            continue;
        }
        Part part{.track = id, .rendered = {}};
        engine::FreezePlan plan = engine::freeze_plan(
            from, id,
            {.sample_rate = engine_.prepared() ? engine_.device_rate() : 48'000,
             .block_frames = engine_.device_block_frames(),
             .taken = files});
        for (engine::FreezeJob& job : plan.jobs) {
            files.push_back(job.part.file);
            part.rendered.push_back(job.part);
            jobs.push_back({.project = std::move(job.project),
                            .settings = std::move(job.settings),
                            .track = id});
        }
        if (!part.rendered.empty()) {
            parts.push_back(std::move(part));
        }
    }
    if (parts.empty()) {
        return "There are no clips to freeze.";
    }
    tracks_.clear();
    for (const Part& part : parts) {
        tracks_.push_back(part.track);
    }
    return render_.begin(
        {.name = "Freeze",
         .jobs = std::move(jobs),
         .still_so = [this, was = engine::RenderedFrom(
                                project_, tracks_, engine::RenderedFrom::Tap::before_strip)] {
             return was.same_in(project_);
         },
         .put =
             [this, parts] {
                 for (const Part& part : parts) {
                     if (project_.track(part.track).frozen) {
                         project_.unfreeze(part.track);
                     }
                     project_.freeze(part.track, part.rendered);
                 }
             },
         .done = {},
         .edited = "The track was edited meanwhile, and is not frozen.",
         .failed = "Freezing came to nothing: "});
}

void Freezer::cancel()
{
    render_.cancel();
}

bool Freezer::is_waiting(TrackId track) const
{
    return running() && std::ranges::count(tracks_, track) != 0;
}

std::string Freezer::unfreeze(const std::vector<TrackId>& tracks)
{
    std::vector<TrackId> frozen = with_clips(tracks);
    std::erase_if(frozen, [this](TrackId id) { return !project_.track(id).frozen; });
    if (frozen.empty()) {
        return "Nothing there is frozen.";
    }
    return editor_.edit("Unfreeze", [&] {
        for (const TrackId id : frozen) {
            project_.unfreeze(id);
        }
    });
}

} // namespace evenflow::app
