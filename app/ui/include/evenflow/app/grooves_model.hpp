// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/control_modulation.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/groove.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::engine {
class Engine;
} // namespace evenflow::engine

namespace evenflow::app {

class ProjectSession;

// The grooves that there are, whoever they come from, and the Project's amount of them (GRV-2,
// GRV-4). What a clip does with one is its own editor's.
//
// The session and the engine must outlive it.
class GroovesModel {
public:
    enum class From : std::uint8_t {
        evenflow,
        user,    // in the user's folder, and maybe copied into the Project
        project, // in this Project alone: it came with it, or its file is gone
    };
    struct Choice {
        engine::Groove groove;
        From from = From::evenflow;

        // As lists show it. Two can have one name, as the names come from clips: the Project's
        // says that it is.
        [[nodiscard]] std::string label() const;
        // Whether the Project's `groove` is a copy of it.
        [[nodiscard]] bool is(const engine::Groove& its) const;
        friend bool operator==(const Choice&, const Choice&) = default;
    };

    GroovesModel(ProjectSession& session, engine::Engine& engine);

    // The folder with the user's.
    void set_folder(std::filesystem::path folder) { folder_ = std::move(folder); }
    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }

    // All that a clip can be given: Evenflow's, the user's and those of the Project that are
    // neither. Reads the folder.
    [[nodiscard]] std::vector<Choice> choices() const;

    // Saves how far what a clip has is off a grid of `step`, called `grid`, as a groove of the
    // user's (GRV-2). Returns what it is called, or why it did not work.
    std::string take(engine::ClipId clip, engine::Tick step, const std::string& grid);

    // Counts on when the folder has changed here, so that a list of choices() knows of it.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }
    void folder_changed() noexcept { ++version_; }

    // ---- Removing one (GRV-8) ---------------------------------------------------------------

    [[nodiscard]] static bool can_remove(const Choice& choice) noexcept
    {
        return choice.from != From::evenflow;
    }
    // What to ask the user first: how many clips of the Project play with it, and that the
    // file does not come back. Empty if an undo brings all of it back and no clip has it.
    [[nodiscard]] std::string question(const Choice& choice) const;
    // Takes it out of the user's folder, and out of the Project with its clips, which is one undo
    // step. Returns why it did not work, or nothing.
    std::string remove(const Choice& choice);

    // ---- The Project's amount (GRV-4), 1 as they are ----------------------------------------

    [[nodiscard]] double amount() const;
    void set_amount(double amount, Gesture gesture = {});
    // What moves it, in its own units.
    [[nodiscard]] ControlModulation amount_modulation() const;
    // As it is heard now.
    [[nodiscard]] double heard_amount() const;

private:
    // The Project's copy of it, if it has one.
    [[nodiscard]] const engine::Groove* in_project(const Choice& choice) const;

    ProjectSession& session_;
    engine::Engine& engine_;
    std::filesystem::path folder_;
    std::uint64_t version_ = 0;
};

} // namespace evenflow::app
