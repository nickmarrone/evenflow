// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// One continuous gesture, such as one drag of a slider: the edits recorded with
// it, one after another, are one undo step (PRJ-30). A view starts one when the
// drag starts and passes it with each edit the drag makes.
//
// There is no end to forget: a step takes a gesture's edits only while it is
// the last step and nothing else has been recorded or undone since, so a
// gesture that is never let go of cannot swallow any other edit.
class Gesture {
public:
    // No gesture: the edit is a step of its own.
    constexpr Gesture() noexcept = default;
    // A gesture unlike every other one made while the app runs.
    [[nodiscard]] static Gesture start() noexcept;

    [[nodiscard]] explicit operator bool() const noexcept { return id_ != 0; }
    friend bool operator==(const Gesture&, const Gesture&) noexcept = default;

private:
    explicit constexpr Gesture(std::uint64_t id) noexcept : id_(id) {}
    std::uint64_t id_ = 0;
};

// The undo history of the open Project (PRJ-30, PRJ-31): the steps the user
// has taken, each with a name for the menus ("Move Clip"), and how many of
// them are done. It lives in memory only, starts empty for each Project, and
// has no limit.
//
// Each step keeps the document as it was after it (engine::ProjectSnapshot),
// sharing with the steps around it what the step did not change: a step costs
// about what its edit changed. Undo, redo and a jump to any step (PRJ-32) put
// that document back; the ids come back with it, so a clip that is in both
// documents is the same clip to the engine and keeps playing.
//
// ProjectEditor records every edit. Selection, view, transport and launches are
// not edits and never record.
//
// UI thread only. The Project must outlive the history.
class UndoHistory {
public:
    // An empty history from the Project as it is now.
    explicit UndoHistory(engine::Project& project);

    // Call after each edit of the Project, naming it as the menus will
    // ("Undo Rename Track"). Adds a step if the document has changed since
    // the current step, discarding the steps that were undone; an edit that
    // changed nothing adds none. With `gesture`, the edit joins the last step
    // if that step was recorded with the same gesture, is the current step,
    // and nothing else has been recorded or undone since.
    void record(std::string name, Gesture gesture = {});

    // record() in its two halves, for an edit that must be handed on before it
    // is a step (ProjectEditor): the document as it is now if it has changed
    // since the current step, and the step it makes.
    [[nodiscard]] std::optional<engine::ProjectSnapshot> unrecorded() const;
    void add(std::string name, Gesture gesture, engine::ProjectSnapshot after);
    // Puts the document back as it was at the current step. Returns false,
    // touching nothing, if it has not changed since.
    bool revert();

    // The steps, oldest first, and how many of them are done: undo takes back
    // step position() - 1, redo does step position().
    [[nodiscard]] std::size_t size() const noexcept { return steps_.size(); }
    [[nodiscard]] std::size_t position() const noexcept { return position_; }
    // Throws std::out_of_range for a step there is not.
    [[nodiscard]] const std::string& name(std::size_t step) const;

    [[nodiscard]] bool can_undo() const noexcept { return position_ > 0; }
    [[nodiscard]] bool can_redo() const noexcept { return position_ < steps_.size(); }
    // The name of the step undo or redo would take back or do; empty if none.
    [[nodiscard]] std::string undo_name() const;
    [[nodiscard]] std::string redo_name() const;

    // Undo and redo. An edit not yet recorded is recorded first (as "Edit"),
    // so it is what an undo takes back. Return false, changing nothing, when
    // there is nothing to undo or redo. They change the Project only: the
    // caller hands it to the engine.
    bool undo();
    bool redo();
    // Puts the document back as it was after `position` steps (0: as the
    // history started), as undoing or redoing step by step would. Returns
    // false, changing nothing, if there is no such position or the history is
    // already there. Record any edit first: this does not.
    bool go_to(std::size_t position);

    // The Project has just been saved: the current step is the saved one.
    void mark_saved() noexcept;
    // The step the document was last saved at, if the history still holds it.
    [[nodiscard]] std::optional<std::size_t> saved_position() const noexcept { return saved_; }

private:
    struct Step {
        std::string name;
        Gesture gesture;
        engine::ProjectSnapshot after;
    };

    // The document after `position` steps.
    [[nodiscard]] const engine::ProjectSnapshot& at(std::size_t position) const;

    engine::Project& project_;
    engine::ProjectSnapshot start_;
    std::vector<Step> steps_;
    std::size_t position_ = 0;
    // Whether the last step may take more of its gesture's edits.
    bool open_ = false;
    std::optional<std::size_t> saved_;
};

} // namespace evenflow::app
