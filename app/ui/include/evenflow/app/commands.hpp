// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The one list of the app's commands: the menus, the keys and the buttons of controllers
// (MAP-9) all take them from here.

#include <span>
#include <string_view>

namespace evenflow::app {

enum CommandId : int {
    open_command = 0x2001,
    save_command,
    save_as_command,
    export_command,
    collect_command,
    remove_unused_command,
    play_stop_command,
    record_command,
    punch_command,
    arm_command,
    quantize_command,
    to_start_command,
    to_end_command,
    loop_command,
    loop_selection_command,
    tap_command,
    back_command,
    release_command,
    lanes_command,
    takes_command,
    next_take_command,
    previous_take_command,
    delete_unused_takes_command,
    record_scene_command,
    keep_command,
    record_below_command,
    launch_command,
    stop_all_command,
    all_back_command,
    stop_all_sound_command,
    cancel_launches_command,
    next_scene_command,
    previous_scene_command,
    nudge_back_command,
    nudge_forward_command,
    duplicate_command,
    select_all_command,
    cut_command,
    copy_command,
    paste_command,
    split_command,
    crossfade_command,
    reverse_command,
    dismiss_gaps_command,
    consolidate_command,
    take_tempo_command,
    crop_command,
    insert_time_command,
    remove_time_command,
    automation_follows_command,
    delete_command,
    group_command,
    ungroup_command,
    settings_command,
    undo_command,
    redo_command,
    history_command,
    plugin_windows_command,
    fill_command,
    scope_command,
    perform_command,
    build_command,
    patch_view_command,
    lock_command,
    map_controllers_command,
    tuning_command,
    tempo_sync_command,
    new_command,
    report_command,
    find_command,
    browser_command,
    timeline_command,
    show_all_command,
    show_selection_command,
    zoom_in_command,
    zoom_out_command,
    add_place_command,
    next_place_command,
    previous_place_command,
    // The first nine places along the Timeline, one after the other.
    first_place_command,
    last_place_command = first_place_command + 8,
};

struct Command {
    CommandId id{};
    // What it is called in the settings, which must stay as it is.
    std::string_view word;
    // It switches something on and off, which a button can follow.
    bool is_switch = false;
    // It is on or off, which a button can show (MAP-13): each switch, and those of which one is on.
    bool has_state = is_switch;
};

// Every one of them.
[[nodiscard]] std::span<const Command> all_commands() noexcept;
// None if there is no such command.
[[nodiscard]] const Command* find_command_named(std::string_view word) noexcept;
[[nodiscard]] const Command* find_command_of(CommandId id) noexcept;

} // namespace evenflow::app
