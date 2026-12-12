// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/status_model.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace evenflow::app {

std::string StatusModel::describe(const engine::Problem& problem)
{
    const std::string subject = std::to_string(problem.subject);
    switch (problem.kind) {
    case engine::ProblemKind::test:
        return "Test problem: the status area is working";
    case engine::ProblemKind::missing_media:
        return "A clip's file is missing (clip " + subject + ")";
    case engine::ProblemKind::missing_plugin:
        return "A plugin is not installed (plugin " + subject + ")";
    case engine::ProblemKind::sandbox_crash:
        return "A plugin's sandbox crashed (plugin " + subject + ")";
    case engine::ProblemKind::sandbox_late:
        return "The plugin sandbox was too slow: its plugins played silence";
    case engine::ProblemKind::lost_sync:
        return "Lost the external sync source";
    case engine::ProblemKind::cv_clipping:
        return "A CV output is clipping (output " + subject + ")";
    case engine::ProblemKind::audio_device:
        return "The audio device is not working";
    case engine::ProblemKind::autosave:
        return "Could not autosave the Project";
    case engine::ProblemKind::project_file:
        return "The Project could not be saved or opened";
    case engine::ProblemKind::plugin_scan:
        return "The scan for plugins found trouble";
    case engine::ProblemKind::plugin_state:
        if (problem.detail == 1) {
            return "A plugin's state could not be saved; the earlier state was kept (plugin "
                   + subject + ")";
        }
        return "A plugin's saved state could not be loaded; it starts with its defaults (plugin "
               + subject + ")";
    case engine::ProblemKind::preferences:
        return "The preferences could not be read or saved";
    }
    return "Unknown problem";
}

void StatusModel::report(const engine::Problem& problem)
{
    report(problem, describe(problem));
}

void StatusModel::report(const engine::Problem& problem, std::string message)
{
    const auto same = std::ranges::find_if(entries_, [&](const Entry& entry) {
        return entry.problem.kind == problem.kind && entry.problem.subject == problem.subject;
    });
    if (same != entries_.end()) {
        ++same->count;
        same->problem = problem;
        same->message = std::move(message);
        return;
    }
    entries_.push_back({next_id_++, problem, std::move(message), 1});
}

std::size_t StatusModel::drain(engine::Engine& engine)
{
    std::size_t taken = 0;
    while (const auto problem = engine.pop_problem()) {
        report(*problem);
        ++taken;
    }
    return taken;
}

bool StatusModel::drop_found_plugins(const engine::Engine& engine)
{
    const auto missing_kind = [](const Entry& entry) {
        return entry.problem.kind == engine::ProblemKind::missing_plugin;
    };
    if (std::ranges::none_of(entries_, missing_kind)) {
        return false;
    }
    const std::vector<engine::DeviceId> missing = engine.missing_plugins();
    return std::erase_if(entries_, [&](const Entry& entry) {
               return missing_kind(entry)
                      && std::ranges::none_of(missing, [&](engine::DeviceId device) {
                             // As the engine names it in a Problem.
                             return static_cast<std::uint32_t>(device) == entry.problem.subject;
                         });
           }) > 0;
}

bool StatusModel::sync_plugin_state(engine::Engine& engine)
{
    bool changed = false;
    const std::vector<engine::DeviceId> refused = engine.plugins_with_refused_state();
    // Devices that are not refused any more, or are gone.
    std::erase_if(state_refused_seen_, [&](engine::DeviceId device) {
        return std::ranges::find(refused, device) == refused.end();
    });
    changed |= std::erase_if(entries_, [&](const Entry& entry) {
                   return entry.problem.kind == engine::ProblemKind::plugin_state
                          && entry.problem.detail == 0
                          && std::ranges::none_of(refused, [&](engine::DeviceId device) {
                                 return static_cast<std::uint32_t>(device) == entry.problem.subject;
                             });
               }) > 0;
    for (const engine::DeviceId device : refused) {
        if (std::ranges::find(state_refused_seen_, device) == state_refused_seen_.end()) {
            state_refused_seen_.push_back(device);
            report({engine::ProblemKind::plugin_state, static_cast<std::uint32_t>(device), 0});
            changed = true;
        }
    }
    for (const engine::DeviceId device : engine.take_plugin_state_failures()) {
        report({engine::ProblemKind::plugin_state, static_cast<std::uint32_t>(device), 1});
        changed = true;
    }
    return changed;
}

bool StatusModel::sync_media(const engine::Project& project)
{
    struct Wanted {
        std::uint32_t subject;
        std::int64_t detail;
        std::string message;
    };
    std::vector<Wanted> wanted;
    for (const engine::OfflineMedia& media : project.offline_media()) {
        const std::size_t clips = media.clips.size();
        wanted.push_back({static_cast<std::uint32_t>(media.clips.front()),
                          static_cast<std::int64_t>(media.fault.kind),
                          media.fault.message + "; " + std::to_string(clips)
                              + (clips == 1 ? " clip plays" : " clips play") + " silence"});
    }
    const auto missing_kind = [](const Entry& entry) {
        return entry.problem.kind == engine::ProblemKind::missing_media;
    };
    bool changed = false;
    std::erase_if(media_seen_, [&](std::uint32_t subject) {
        return std::ranges::none_of(wanted, [&](const Wanted& one) { return one.subject == subject; });
    });
    changed |= std::erase_if(entries_, [&](const Entry& entry) {
                   return missing_kind(entry)
                          && std::ranges::none_of(wanted, [&](const Wanted& one) {
                                 return one.subject == entry.problem.subject;
                             });
               }) > 0;
    for (const Wanted& one : wanted) {
        const engine::Problem problem{engine::ProblemKind::missing_media, one.subject, one.detail};
        if (std::ranges::find(media_seen_, one.subject) == media_seen_.end()) {
            media_seen_.push_back(one.subject);
            report(problem, one.message);
            changed = true;
            continue;
        }
        // Listed, or dismissed: a change of reason or of count shows if listed.
        const auto listed = std::ranges::find_if(entries_, [&](const Entry& entry) {
            return missing_kind(entry) && entry.problem.subject == one.subject;
        });
        if (listed != entries_.end() && listed->message != one.message) {
            listed->message = one.message;
            listed->problem = problem;
            changed = true;
        }
    }
    return changed;
}

void StatusModel::dismiss(int id)
{
    std::erase_if(entries_, [id](const Entry& entry) { return entry.id == id; });
}

void StatusModel::resolve(engine::ProblemKind kind, std::uint32_t subject)
{
    std::erase_if(entries_, [&](const Entry& entry) {
        return entry.problem.kind == kind && entry.problem.subject == subject;
    });
}

std::string StatusModel::summary() const
{
    if (entries_.empty()) {
        return "No problems";
    }
    if (entries_.size() == 1) {
        return entries_.front().message;
    }
    return std::to_string(entries_.size()) + " problems";
}

} // namespace evenflow::app
