// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/app_commands.hpp>

#include <evenflow/app/app_preferences.hpp>
#include <evenflow/app/project_models.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/window_frame.hpp>
#include <evenflow/engine/engine.hpp>

#include <cstddef>

namespace evenflow::app {
namespace {

bool is_place(CommandId id)
{
    return id >= first_place_command && id <= last_place_command;
}

// While it counts in, Play / Stop stops it too.
bool plays(engine::Engine& engine)
{
    const engine::TransportState state = engine.transport().state();
    return state.playing || state.count_in > 0;
}

} // namespace

std::optional<Edit> edit_of(CommandId id) noexcept
{
    switch (id) {
    case copy_command: return Edit::copy;
    case cut_command: return Edit::cut;
    case paste_command: return Edit::paste;
    case duplicate_command: return Edit::duplicate;
    case select_all_command: return Edit::select_all;
    case delete_command: return Edit::remove;
    case split_command: return Edit::split;
    case crossfade_command: return Edit::crossfade;
    case reverse_command: return Edit::reverse;
    case dismiss_gaps_command: return Edit::dismiss_dropout_marks;
    case consolidate_command: return Edit::consolidate;
    case take_tempo_command: return Edit::take_tempo;
    case crop_command: return Edit::crop;
    case insert_time_command: return Edit::insert_time;
    case remove_time_command: return Edit::remove_time;
    case quantize_command: return Edit::quantize;
    case next_take_command: return Edit::next_take;
    case previous_take_command: return Edit::previous_take;
    case delete_unused_takes_command: return Edit::remove_unused_takes;
    case arm_command: return Edit::arm;
    case loop_selection_command: return Edit::loop_range;
    default: return std::nullopt;
    }
}

CommandState AppCommands::state(CommandId id) const
{
    return {.can = can(id), .on = is_on(id)};
}

bool AppCommands::can(CommandId id) const
{
    ProjectSession* const session = window_.session();
    ProjectModels* const models = window_.models();
    const EditCommands* const edits = window_.edits();
    const FrameChoices& choices = window_.choices();
    const bool shown = edits != nullptr; // a Project, in the window
    const bool timeline = choices.timeline && !choices.lower_fills;
    // A clip or a Scene of the Grid is out of sight in the Timeline: no key is to launch it.
    const auto unseen = [&] {
        using Kind = GridModel::Selection::Kind;
        const Kind kind = session->grid().selection().kind;
        return choices.timeline && kind != Kind::track && kind != Kind::main;
    };

    switch (id) {
    // These take time to find a Project for, or need none.
    case new_command:
    case open_command:
    case save_command:
    case save_as_command:
    case export_command:
    case collect_command:
    case play_stop_command:
    case settings_command:
    case report_command:
    case fill_command:
    case scope_command:
    case perform_command:
    case build_command:
    case timeline_command:
    case patch_view_command:
    case automation_follows_command: return true;

    case remove_unused_command:
    case tuning_command:
    case tempo_sync_command:
    case history_command:
    case map_controllers_command:
    case lock_command:
    case stop_all_command:
    case record_command:
    case punch_command:
    case stop_all_sound_command:
    case cancel_launches_command: return session != nullptr;

    case undo_command: return session != nullptr && session->history().can_undo();
    case redo_command: return session != nullptr && session->history().can_redo();
    case plugin_windows_command: return models != nullptr && models->editors.any_open();

    case find_command:
    case browser_command:
    case to_start_command:
    case to_end_command:
    case loop_command:
    case tap_command:
    case add_place_command:
    case next_place_command:
    case previous_place_command: return shown;
    // They say themselves why there is nothing to do.
    case arm_command:
    case quantize_command: return shown;
    case release_command:
        return shown && models->opened() != nullptr && models->opened()->modulation.holds_any();

    case show_all_command:
    case zoom_in_command:
    case zoom_out_command: return timeline;
    case show_selection_command:
        return timeline && shown && models->opened() != nullptr
               && models->opened()->timeline_editor.selected_range().has_value();
    case lanes_command:
    case takes_command: return timeline && shown;

    case launch_command:
        return session != nullptr
               && ((session->grid().can_launch_selection() && !unseen())
                   || session->grid().launch_is_pressed());
    case record_scene_command:
        return session != nullptr && !unseen() && session->grid().can_record_scene();
    case record_below_command:
        return session != nullptr && session->inputs().armed_count() > 0;
    case keep_command: return session != nullptr && session->kept().remembers();
    case all_back_command:
    case back_command: return session != nullptr && session->grid().any_can_go_back();
    case next_scene_command:
    case previous_scene_command: return session != nullptr && !choices.timeline;
    case nudge_back_command:
    case nudge_forward_command: return session != nullptr && session->grid().can_nudge();
    case group_command: return session != nullptr && session->grid().can_group();
    case ungroup_command: return session != nullptr && session->grid().can_ungroup();

    case copy_command:
    case cut_command:
    case paste_command:
        if (window_.typing()) {
            return true; // they are the text field's
        }
        break;
    default: break;
    }
    if (const auto edit = edit_of(id)) {
        return shown && (*edit == Edit::paste ? !edits->pastes().empty() : edits->can(*edit));
    }
    return is_place(id) && shown;
}

std::optional<bool> AppCommands::is_on(CommandId id) const
{
    ProjectSession* const session = window_.session();
    ProjectModels* const models = window_.models();
    const FrameChoices& choices = window_.choices();
    switch (id) {
    case play_stop_command: return plays(engine_);
    case record_command:
        return session != nullptr && session->recorder().state() != RecordModel::State::off;
    case punch_command: return session != nullptr && session->recorder().settings().punches;
    case loop_command: return window_.edits() != nullptr && session->project().loops();
    case automation_follows_command: return window_.preferences().automation_follows_clips;
    case lock_command: return session != nullptr && session->edit_lock().on();
    case fill_command: return choices.lower_fills;
    case timeline_command: return choices.timeline;
    case patch_view_command: return choices.patch_view;
    case perform_command: return choices.layout == WindowLayout::perform;
    case build_command: return choices.layout == WindowLayout::build;
    case browser_command: return window_.browser_shows();
    case scope_command: return window_.scope_shows();
    case map_controllers_command:
        return window_.edits() != nullptr && models->opened() != nullptr
               && models->opened()->controllers.on();
    default: return std::nullopt;
    }
}

AppCommands::Done AppCommands::run(CommandId id)
{
    // Nothing is played or edited while an export runs (EXP-12); not even from its window.
    if (window_.exporting()) {
        return Done::here;
    }
    ProjectSession* const session = window_.session();
    if (id == play_stop_command) {
        (void)(plays(engine_) ? engine_.transport().stop() : engine_.transport().play());
        return Done::here;
    }
    if (session != nullptr) {
        switch (id) {
        case lock_command: session->edit_lock().set(!session->edit_lock().on()); return Done::here;
        case all_back_command: session->grid().all_back_to_timeline(); return Done::here;
        case keep_command: session->kept().keep(); return Done::here;
        case record_command: session->recorder().toggle(); return Done::here;
        case punch_command:
            session->recorder().set_punches(!session->recorder().settings().punches);
            return Done::here;
        case stop_all_command: session->grid().stop_all(); return Done::here;
        case stop_all_sound_command: session->grid().stop_all_sound(); return Done::here;
        case next_scene_command:
        case previous_scene_command:
            session->grid().select_next_scene(id == previous_scene_command);
            return Done::here;
        case cancel_launches_command: session->grid().cancel_launches(); return Done::here;
        case nudge_back_command:
        case nudge_forward_command:
            session->grid().nudge_playing(id == nudge_back_command ? -1 : 1);
            return Done::here;
        default: break;
        }
    }
    OpenProjectModels* const open =
        window_.edits() != nullptr ? window_.models()->opened() : nullptr;
    if (open != nullptr) {
        switch (id) {
        case to_start_command: open->timeline.locate(0); return Done::here;
        case to_end_command: open->timeline.locate(open->timeline.end()); return Done::here;
        case loop_command: open->timeline.set_loops(!open->timeline.loops()); return Done::here;
        case release_command: open->modulation.release_all(); return Done::here;
        case next_place_command: (void)open->places.go_to_next(); return Done::here;
        case previous_place_command: (void)open->places.go_to_previous(); return Done::here;
        default: break;
        }
        if (is_place(id)) {
            (void)open->places.go_to_number(static_cast<std::size_t>(id - first_place_command));
            return Done::here;
        }
    }
    return Done::by_the_window;
}

} // namespace evenflow::app
