// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/commands.hpp>

#include <algorithm>
#include <array>

namespace evenflow::app {

namespace {

constexpr std::array commands{
    Command{open_command, "open"},
    Command{save_command, "save"},
    Command{save_as_command, "save_as"},
    Command{export_command, "export"},
    Command{collect_command, "collect"},
    Command{remove_unused_command, "remove_unused"},
    Command{tuning_command, "tuning"},
    Command{tempo_sync_command, "tempo_sync"},
    Command{play_stop_command, "play_stop", true},
    Command{record_command, "record", true},
    Command{punch_command, "punch", true},
    Command{arm_command, "arm"},
    Command{quantize_command, "quantize"},
    Command{to_start_command, "to_start"},
    Command{to_end_command, "to_end"},
    Command{loop_command, "loop", true},
    Command{loop_selection_command, "loop_selection"},
    Command{tap_command, "tap"},
    Command{back_command, "back"},
    Command{release_command, "release"},
    Command{lanes_command, "lanes"},
    Command{takes_command, "takes"},
    Command{next_take_command, "next_take"},
    Command{previous_take_command, "previous_take"},
    Command{delete_unused_takes_command, "delete_unused_takes"},
    Command{record_scene_command, "record_scene"},
    Command{keep_command, "keep"},
    Command{record_below_command, "record_below"},
    Command{launch_command, "launch"},
    Command{stop_all_command, "stop_all"},
    Command{all_back_command, "all_back"},
    Command{stop_all_sound_command, "stop_all_sound"},
    Command{cancel_launches_command, "cancel_launches"},
    Command{next_scene_command, "next_scene"},
    Command{previous_scene_command, "previous_scene"},
    Command{nudge_back_command, "nudge_back"},
    Command{nudge_forward_command, "nudge_forward"},
    Command{duplicate_command, "duplicate"},
    Command{select_all_command, "select_all"},
    Command{cut_command, "cut"},
    Command{copy_command, "copy"},
    Command{paste_command, "paste"},
    Command{split_command, "split"},
    Command{crossfade_command, "crossfade"},
    Command{reverse_command, "reverse"},
    Command{dismiss_gaps_command, "dismiss_gaps"},
    Command{consolidate_command, "consolidate"},
    Command{take_tempo_command, "take_tempo"},
    Command{crop_command, "crop"},
    Command{insert_time_command, "insert_time"},
    Command{remove_time_command, "remove_time"},
    Command{automation_follows_command, "automation_follows", true},
    Command{delete_command, "delete"},
    Command{group_command, "group"},
    Command{ungroup_command, "ungroup"},
    Command{settings_command, "settings"},
    Command{undo_command, "undo"},
    Command{redo_command, "redo"},
    Command{history_command, "history"},
    Command{plugin_windows_command, "plugin_windows"},
    Command{fill_command, "fill", true},
    Command{scope_command, "scope", true},
    Command{perform_command, "perform", false, true},
    Command{build_command, "build", false, true},
    Command{patch_view_command, "patch_view", true},
    Command{lock_command, "lock", true},
    Command{map_controllers_command, "map_controllers", true},
    Command{new_command, "new"},
    Command{report_command, "report"},
    Command{find_command, "find"},
    Command{browser_command, "browser", true},
    Command{timeline_command, "timeline", true},
    Command{show_all_command, "show_all"},
    Command{show_selection_command, "show_selection"},
    Command{zoom_in_command, "zoom_in"},
    Command{zoom_out_command, "zoom_out"},
    Command{add_place_command, "add_place"},
    Command{next_place_command, "next_place"},
    Command{previous_place_command, "previous_place"},
    Command{static_cast<CommandId>(first_place_command + 0), "place_1"},
    Command{static_cast<CommandId>(first_place_command + 1), "place_2"},
    Command{static_cast<CommandId>(first_place_command + 2), "place_3"},
    Command{static_cast<CommandId>(first_place_command + 3), "place_4"},
    Command{static_cast<CommandId>(first_place_command + 4), "place_5"},
    Command{static_cast<CommandId>(first_place_command + 5), "place_6"},
    Command{static_cast<CommandId>(first_place_command + 6), "place_7"},
    Command{static_cast<CommandId>(first_place_command + 7), "place_8"},
    Command{static_cast<CommandId>(first_place_command + 8), "place_9"},
};
static_assert(static_cast<std::size_t>(commands.back().id - commands.front().id + 1)
                  == commands.size(),
              "every command has its place in the list");

} // namespace

std::span<const Command> all_commands() noexcept
{
    return commands;
}

const Command* find_command_named(std::string_view word) noexcept
{
    const auto* const end = commands.data() + commands.size();
    const auto* const found = std::find_if(
        commands.data(), end, [word](const Command& each) { return each.word == word; });
    return found != end ? found : nullptr;
}

const Command* find_command_of(CommandId id) noexcept
{
    const auto* const end = commands.data() + commands.size();
    const auto* const found = std::find_if(
        commands.data(), end, [id](const Command& each) { return each.id == id; });
    return found != end ? found : nullptr;
}

} // namespace evenflow::app
