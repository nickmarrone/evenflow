// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What each of the app's commands stands at, and what it does: for the menus, the keys and the
// buttons of controllers alike (MAP-9, MAP-13). Without a window: that is a CommandWindow.

#include <evenflow/app/commands.hpp>
#include <evenflow/app/edit_commands.hpp>

#include <optional>

namespace evenflow::engine {
class Engine;
}

namespace evenflow::app {

struct AppPreferences;
struct FrameChoices;
class ProjectModels;
class ProjectSession;

// What the commands ask of the window and of the program around it.
class CommandWindow {
public:
    // Null until there are some.
    [[nodiscard]] virtual ProjectSession* session() const = 0;
    [[nodiscard]] virtual ProjectModels* models() const = 0;
    // Those of the Project that the window shows; null while it shows none.
    [[nodiscard]] virtual const EditCommands* edits() const = 0;

    [[nodiscard]] virtual const FrameChoices& choices() const = 0;
    [[nodiscard]] virtual const AppPreferences& preferences() const = 0;
    [[nodiscard]] virtual bool exporting() const = 0; // an export runs
    [[nodiscard]] virtual bool typing() const = 0;    // in a text field
    [[nodiscard]] virtual bool browser_shows() const = 0;
    [[nodiscard]] virtual bool scope_shows() const = 0;

protected:
    ~CommandWindow() = default;
};

struct CommandState {
    bool can = true; // be chosen now
    // Of a command with Command::has_state: whether it is on.
    std::optional<bool> on{};
};

// The command of the Edit menu that is for what is selected, if it is one.
[[nodiscard]] std::optional<Edit> edit_of(CommandId id) noexcept;

// UI thread only. All it is given must outlive it.
class AppCommands {
public:
    AppCommands(engine::Engine& engine, const CommandWindow& window)
        : engine_(engine), window_(window)
    {
    }

    [[nodiscard]] CommandState state(CommandId id) const;

    enum class Done { here, by_the_window };
    // Does it, if it is one that needs nothing of the window. The others are the window's: they
    // open one, ask for a file, or go by what has the keys.
    Done run(CommandId id);

private:
    [[nodiscard]] bool can(CommandId id) const;
    [[nodiscard]] std::optional<bool> is_on(CommandId id) const;

    engine::Engine& engine_;
    const CommandWindow& window_;
};

} // namespace evenflow::app
