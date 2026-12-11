// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/status_model.hpp>

#include <algorithm>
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
