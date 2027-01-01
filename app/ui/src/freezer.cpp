// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/freezer.hpp>

#include <evenflow/engine/engine.hpp>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <utility>

namespace evenflow::app {

using engine::Track;
using engine::TrackId;

Freezer::Freezer(ProjectEditor& editor, engine::Engine& engine)
    : editor_(editor), project_(editor.project()), engine_(engine), queue_(engine)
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
        Part part{.before = project_.track(id), .rendered = {}};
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
    if (std::string refused = queue_.begin(std::move(jobs)); !refused.empty()) {
        return refused;
    }
    parts_ = std::move(parts);
    song_ = project_.tempo_map();
    return {};
}

void Freezer::cancel()
{
    queue_.cancel();
    parts_.clear();
}

bool Freezer::is_waiting(TrackId track) const
{
    return std::ranges::any_of(parts_,
                               [track](const Part& part) { return part.before.id == track; });
}

bool Freezer::changed() const
{
    return !(song_ == project_.tempo_map())
           || std::ranges::any_of(parts_, [this](const Part& part) {
                  const auto now = std::ranges::find(project_.tracks(), part.before.id, &Track::id);
                  if (now == project_.tracks().end()) {
                      return true;
                  }
                  // The strip goes on working, and is not in what is rendered.
                  return now->devices != part.before.devices || now->slots != part.before.slots
                         || now->timeline != part.before.timeline
                         || now->modulators != part.before.modulators;
              });
}

std::string Freezer::failed(const std::string& why)
{
    cancel();
    return "Freezing came to nothing: " + why;
}

std::string Freezer::poll()
{
    if (!running()) {
        return {};
    }
    if (changed()) {
        cancel();
        return "The track was edited meanwhile, and is not frozen.";
    }
    switch (queue_.poll()) {
    case RenderQueue::State::rendering: return {};
    case RenderQueue::State::failed: return failed(queue_.failure());
    case RenderQueue::State::done: break;
    }
    return finish();
}

std::string Freezer::finish()
{
    std::string refused;
    try {
        refused = editor_.edit("Freeze", [&] {
            for (const Part& part : parts_) {
                if (project_.track(part.before.id).frozen) {
                    project_.unfreeze(part.before.id);
                }
                project_.freeze(part.before.id, part.rendered);
            }
        });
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
