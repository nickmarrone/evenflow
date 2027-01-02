// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/command_mappings.hpp>

#include "settings_text.hpp"

#include <algorithm>
#include <array>
#include <sstream>
#include <utility>

namespace evenflow::app {

namespace {

constexpr SettingsFormat file_format{"evenflow-command-mappings", 1, "controller settings"};

constexpr std::array<std::pair<engine::ControlKind, std::string_view>, 5> kinds{{
    {engine::ControlKind::note, "note"},
    {engine::ControlKind::control_change, "cc"},
    {engine::ControlKind::program_change, "program"},
    {engine::ControlKind::pitch_bend, "bend"},
    {engine::ControlKind::channel_pressure, "pressure"},
}};

engine::ControlTrigger::Does done_by_engine(CommandId command)
{
    switch (command) {
    case play_stop_command:
        return engine::ControlTrigger::Does::play_or_stop;
    case stop_all_sound_command:
        return engine::ControlTrigger::Does::stop_all_sound;
    default:
        return engine::ControlTrigger::Does::nothing;
    }
}

} // namespace

std::optional<std::string> refusal(const CommandMapping& mapping)
{
    if (auto refused = engine::refusal(mapping.port, mapping.control)) {
        return refused;
    }
    if (mapping.port.find_first_of("\r\n") != std::string::npos) {
        return "a port's name has no line breaks";
    }
    if (mapping.control.kind == engine::ControlKind::fine_control_change) {
        return "a control of 14 bits is no button";
    }
    const Command* const command = find_command_of(mapping.command);
    if (command == nullptr) {
        return "there is no such command";
    }
    if (mapping.follows && !command->is_switch) {
        return "only a switch can follow a button";
    }
    return std::nullopt;
}

std::string CommandMappings::add(CommandMapping mapping)
{
    if (auto refused = refusal(mapping)) {
        return *refused;
    }
    entries_.push_back({++last_id_, std::move(mapping)});
    return {};
}

void CommandMappings::remove(std::uint32_t id)
{
    std::erase_if(entries_, [id](const Entry& each) { return each.id == id; });
}

std::string CommandMappings::set(std::uint32_t id, CommandMapping mapping)
{
    if (auto refused = refusal(mapping)) {
        return *refused;
    }
    const auto found = std::ranges::find(entries_, id, &Entry::id);
    if (found == entries_.end()) {
        return "That mapping is gone.";
    }
    found->mapping = std::move(mapping);
    return {};
}

std::vector<engine::ControlTrigger> CommandMappings::triggers() const
{
    std::vector<engine::ControlTrigger> all;
    for (const Entry& each : entries_) {
        all.push_back({.id = each.id,
                       .port = each.mapping.port,
                       .control = each.mapping.control,
                       .does = done_by_engine(each.mapping.command),
                       .follows = each.mapping.follows});
    }
    return all;
}

std::vector<CommandMappings::Run>
CommandMappings::runs(std::span<const engine::ControlPress> presses,
                      const std::function<bool(CommandId)>& is_on) const
{
    std::vector<Run> all;
    for (const engine::ControlPress& press : presses) {
        const auto found = std::ranges::find(entries_, press.trigger, &Entry::id);
        if (press.mapping || found == entries_.end()) { // the Project's own, or gone
            continue;
        }
        const CommandId command = found->mapping.command;
        if (done_by_engine(command) != engine::ControlTrigger::Does::nothing) {
            continue; // it has
        }
        if (command == launch_command) { // a clip can sound for as long as it is held
            all.push_back({command, press.down, press.seconds});
        } else if (!found->mapping.follows) {
            if (press.down) {
                all.push_back({.command = command, .seconds = press.seconds});
            }
        } else {
            // What was asked for before in these presses counts as done.
            const bool turned = std::ranges::count(all, command, &Run::command) % 2 != 0;
            if ((is_on(command) != turned) != press.down) {
                all.push_back({.command = command, .seconds = press.seconds});
            }
        }
    }
    return all;
}

std::filesystem::path command_mappings_file(const std::filesystem::path& settings_folder)
{
    return settings_folder / "controllers.conf";
}

std::string to_text(const CommandMappings& mappings)
{
    std::ostringstream out;
    out << settings_header(file_format);
    for (const CommandMappings::Entry& each : mappings.entries()) {
        const CommandMapping& mapping = each.mapping;
        const auto kind = std::ranges::find_if(
            kinds, [&mapping](const auto& known) { return known.first == mapping.control.kind; });
        out << "command\t" << find_command_of(mapping.command)->word << '\t'
            << (mapping.follows ? "follows" : "presses") << '\t' << kind->second << '\t'
            << int{mapping.control.number} << '\t' << int{mapping.control.channel.value_or(0)}
            << '\t' << escape(mapping.port) << '\n';
    }
    return out.str();
}

std::optional<CommandMappings> command_mappings_from_text(std::string_view text,
                                                          std::string* error)
{
    const auto lines = read_settings_lines(text, file_format, error);
    if (!lines) {
        return std::nullopt;
    }
    CommandMappings mappings;
    for (const SettingsLine& fields : *lines) {
        if (fields[0] != "command") {
            continue; // from a newer version
        }
        int number = 0;
        int channel = 0;
        if (fields.size() != 7 || (fields[2] != "follows" && fields[2] != "presses")
            || !whole_int(fields[4], number) || !whole_int(fields[5], channel) || number < 0
            || number > 127 || channel < 0 || channel > 16) {
            return settings_error(error, "a command line needs a command, how it is pressed, a "
                                         "control with its number and channel, and a port");
        }
        const Command* const command = find_command_named(fields[1]);
        const auto kind = std::ranges::find_if(
            kinds, [&fields](const auto& known) { return known.second == fields[3]; });
        if (command == nullptr || kind == kinds.end()) {
            continue;
        }
        CommandMapping mapping{.port = unescape(fields[6]),
                               .control = {.kind = kind->first,
                                           .number = static_cast<std::uint8_t>(number)},
                               .command = command->id,
                               .follows = fields[2] == "follows"};
        if (channel > 0) {
            mapping.control.channel = static_cast<std::uint8_t>(channel);
        }
        if (std::string refused = mappings.add(std::move(mapping)); !refused.empty()) {
            return settings_error(error, std::move(refused));
        }
    }
    return mappings;
}

bool save_command_mappings(const std::filesystem::path& file, const CommandMappings& mappings,
                           std::string* error)
{
    return save_settings_text(file, to_text(mappings), error);
}

std::optional<CommandMappings> load_command_mappings(const std::filesystem::path& file,
                                                     std::string* error)
{
    const auto text = load_settings_text(file, error);
    return text ? command_mappings_from_text(*text, error) : std::nullopt;
}

} // namespace evenflow::app
