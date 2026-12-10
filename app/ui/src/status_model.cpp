// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/status_model.hpp>

#include <algorithm>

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
    case engine::ProblemKind::lost_sync:
        return "Lost the external sync source";
    case engine::ProblemKind::cv_clipping:
        return "A CV output is clipping (output " + subject + ")";
    }
    return "Unknown problem";
}

void StatusModel::report(const engine::Problem& problem)
{
    const auto same = std::ranges::find_if(entries_, [&](const Entry& entry) {
        return entry.problem.kind == problem.kind && entry.problem.subject == problem.subject;
    });
    if (same != entries_.end()) {
        ++same->count;
        same->problem = problem;
        same->message = describe(problem);
        return;
    }
    entries_.push_back({next_id_++, problem, describe(problem), 1});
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

void StatusModel::dismiss(int id)
{
    std::erase_if(entries_, [id](const Entry& entry) { return entry.id == id; });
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
