// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the buttons, pads and pedals of controllers do that is none of the Project's: the
// commands of the app (MAP-9). They are kept on the computer and count in every Project (MAP-4).

#include <evenflow/app/commands.hpp>

#include <evenflow/engine/controller_mapping.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

struct CommandMapping {
    // The input port's name; the mapping stays while the port is missing.
    std::string port;
    engine::ControlMessages control{.kind = engine::ControlKind::note};
    CommandId command = play_stop_command;
    // A switch is on for as long as the button is down.
    bool follows = false;

    friend bool operator==(const CommandMapping&, const CommandMapping&) = default;
};

// Why it cannot be; none where it can.
[[nodiscard]] std::optional<std::string> refusal(const CommandMapping& mapping);

class CommandMappings {
public:
    struct Entry {
        std::uint32_t id = 0; // unlike any before it; not kept
        CommandMapping mapping;
    };
    [[nodiscard]] const std::vector<Entry>& entries() const noexcept { return entries_; }
    // Returns why not, or nothing.
    std::string add(CommandMapping mapping);
    void remove(std::uint32_t id);
    // Returns why not, or nothing.
    std::string set(std::uint32_t id, CommandMapping mapping);

    // For the engine, which does by itself what has to be on time.
    [[nodiscard]] std::vector<engine::ControlTrigger> triggers() const;

    // What is to be done for these presses. `down` is false only for a command that goes on
    // for as long as the button is down.
    struct Run {
        CommandId command{};
        bool down = true;
        double seconds = 0.0; // of its press (ControlPress)
        friend bool operator==(const Run&, const Run&) = default;
    };
    [[nodiscard]] std::vector<Run> runs(std::span<const engine::ControlPress> presses,
                                        const std::function<bool(CommandId)>& is_on) const;

private:
    std::vector<Entry> entries_;
    std::uint32_t last_id_ = 0;
};

[[nodiscard]] std::filesystem::path
command_mappings_file(const std::filesystem::path& settings_folder);
[[nodiscard]] std::string to_text(const CommandMappings& mappings);
// Those that this version does not know are left out.
[[nodiscard]] std::optional<CommandMappings> command_mappings_from_text(std::string_view text,
                                                                        std::string* error = nullptr);
bool save_command_mappings(const std::filesystem::path& file, const CommandMappings& mappings,
                           std::string* error = nullptr);
[[nodiscard]] std::optional<CommandMappings>
load_command_mappings(const std::filesystem::path& file, std::string* error = nullptr);

} // namespace evenflow::app
