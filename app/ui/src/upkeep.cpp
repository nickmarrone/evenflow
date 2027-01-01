// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/expression_notice.hpp>
#include <evenflow/app/tuning_model.hpp>
#include <evenflow/app/upkeep.hpp>
#include <evenflow/engine/path_text.hpp>

#include <optional>
#include <string>

namespace evenflow::app {

Upkeep::Upkeep(engine::Engine& engine, ProjectSession& session, StatusModel& status)
    : engine_(engine), session_(session), status_(status), generation_(session.generation())
{
}

void Upkeep::tick() noexcept
{
    engine_.reclaim();
    // Each on its own: a Project that will not compile just now must not keep
    // the status from saying so.
    try {
        (void)engine_.poll_plugins();
    } catch (...) {
        // Compiling allocates; if that failed, the next tick tries again.
    }
    try {
        for (const engine::DevicePluginEdit& made : engine_.plugins().take_edits()) {
            if (made.edit.kind == engine::PluginEdit::Kind::begin) {
                session_.touch({made.device, made.edit.parameter});
            }
            session_.editor().follow_plugin_edit(made);
        }
    } catch (...) {
        // Listing them allocates; those that follow still come.
    }
    try {
        follow_status();
    } catch (...) {
        // Listing a problem allocates too.
    }
}

void Upkeep::follow_status()
{
    if (session_.generation() != generation_) {
        // Before draining: what the engine posted while opening is about the
        // new Project.
        status_.project_replaced();
        generation_ = session_.generation();
    }
    (void)status_.drain(engine_, session_.project());
    status_.follow_dropouts(engine_.performance().dropouts());
    (void)status_.drop_found_plugins(engine_.plugins());
    // The transport says it has lost the clock before the engine reports it.
    (void)status_.drop_regained_clock(engine_.transport().state());
    (void)status_.sync_plugin_state(engine_.plugins());
    for (const engine::DeviceId device : session_.take_unread_plugin_states()) {
        status_.report({engine::ProblemKind::plugin_state, static_cast<std::uint32_t>(device), 1});
    }
    status_.sync_crashed_plugins(engine_.plugins(), session_.project());
    session_.let_go_of_unreadable();
    (void)status_.sync_media(session_.project());
    (void)status_.sync_hardware(session_.project(), hardware_there(engine_));
    status_.follow(engine::ProblemKind::recording_disk, session_.recorder().disk_trouble());
    std::string no_tuning;
    std::string no_expression;
    for (const engine::Track& track : session_.project().tracks()) {
        if (const std::string said = untuned(session_.project(), track, engine_.plugins());
            !said.empty()) {
            no_tuning += (no_tuning.empty() ? "" : " ") + said;
        }
        if (const std::string said =
                unexpressed(track, engine_.plugins(), engine_.connections().midi_inputs);
            !said.empty()) {
            no_expression += (no_expression.empty() ? "" : " ") + said;
        }
    }
    status_.follow(engine::ProblemKind::unexpressed,
                   no_expression.empty() ? std::nullopt : std::optional(no_expression));
    status_.follow(engine::ProblemKind::untuned,
                   no_tuning.empty() ? std::nullopt
                                     : std::optional(no_tuning + " It can be tuned by pitch bend: "
                                                                 "File, Tuning"));
    std::optional<std::string> found;
    for (const engine::ListedRecording& each : session_.found_recordings()) {
        found = (found ? *found + ", " : std::string("Recordings found: "))
                + engine::utf8(each.file.filename());
    }
    if (found) {
        *found += ". A crash left them out of this Project.";
    }
    status_.follow(engine::ProblemKind::recording_found, found);
    const std::optional<std::string> autosave = session_.autosaver().last_error();
    status_.follow(engine::ProblemKind::autosave,
                   autosave ? std::optional("Could not autosave the Project: " + *autosave)
                            : std::nullopt);
}

} // namespace evenflow::app
