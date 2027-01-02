// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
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

// A change of a plugin's own settings, which are not in the document (PRJ-13), so that a
// step tells of it beside the document: of one parameter, or of the whole of the state A or
// B that the plugin was not in (DEV-1).
struct PluginChange {
    engine::DeviceId device{};
    // The state that changed.
    bool in_b = false;
    // Nothing for the whole state.
    std::optional<std::uint32_t> parameter{};
    double before = 0.0;
    double after = 0.0;
    std::optional<std::string> state_before{};
    std::optional<std::string> state_after{};

    [[nodiscard]] bool same_thing(const PluginChange& other) const noexcept
    {
        return device == other.device && in_b == other.in_b && parameter == other.parameter;
    }
    [[nodiscard]] bool changes_nothing() const noexcept
    {
        return before == after && state_before == state_after;
    }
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
    // The plugin has just made `change`: a step like the others, or a part of the last one
    // by `gesture`. A gesture that changes several things is named `several`.
    void record_plugin(std::string name, const PluginChange& change, Gesture gesture = {},
                       const std::string& several = {});
    // What the last undo(), redo() or go_to() changes of the plugins' settings, in order:
    // the `after` of each is to be set. The caller does that.
    [[nodiscard]] const std::vector<PluginChange>& plugins_to_restore() const noexcept
    {
        return to_restore_;
    }
    // Whether the plugins' settings, as far as steps tell, differ from the last
    // mark_saved(), or else from the start.
    [[nodiscard]] bool plugins_unsaved() const;
    // Another number after each change of them.
    [[nodiscard]] std::uint64_t plugin_revision() const noexcept { return plugin_revision_; }

    // Puts the document back as it was at the current step. Returns false,
    // touching nothing, if it has not changed since.
    bool revert();

    // The document as it was at the current step.
    [[nodiscard]] const engine::ProjectSnapshot& now() const { return at(position_); }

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

    // Sets the Project's tempo or time signature without a step, as a Scene that starts does
    // (GRID-46). Undo and redo leave it so too, up to the steps that change it.
    void set_unrecorded(std::optional<engine::Tempo> tempo,
                        const std::optional<engine::TimeSignature>& signature);

    // The Project has just been saved: the current step is the saved one.
    void mark_saved() noexcept;
    // The step the document was last saved at, if the history still holds it.
    [[nodiscard]] std::optional<std::size_t> saved_position() const noexcept { return saved_; }

    // Calls `visit` with the document as it was at each position.
    template <class Visit> void for_each_document(Visit&& visit) const
    {
        visit(start_);
        for (const Step& step : steps_) {
            visit(step.after);
        }
    }

private:
    struct Step {
        std::string name;
        Gesture gesture;
        engine::ProjectSnapshot after;
        std::vector<PluginChange> plugins{};
    };

    // The document after `position` steps.
    [[nodiscard]] const engine::ProjectSnapshot& at(std::size_t position) const;
    // Has `change` make another of the document at the current step, and of those of the
    // steps on either side of it for as long as `same` holds.
    template <class Same, class Change> void amend(Same same, Change change);

    engine::Project& project_;
    engine::ProjectSnapshot start_;
    // A deque, whose room does not double: a step costs what it holds.
    std::deque<Step> steps_;
    std::size_t position_ = 0;
    // Whether the last step may take more of its gesture's edits.
    bool open_ = false;
    std::optional<std::size_t> saved_;

    // What going from one position to another changes of the plugins' settings.
    [[nodiscard]] std::vector<PluginChange> plugins_between(std::size_t from,
                                                            std::size_t to) const;
    // The steps after the current one go.
    void discard_undone();

    std::vector<PluginChange> to_restore_;
    std::uint64_t plugin_revision_ = 0;
    // The position the plugins' settings were saved at; if that is gone, the one before it
    // that is left, and whether they were others there.
    std::size_t plugins_saved_ = 0;
    bool plugins_saved_gone_ = false;
};

} // namespace evenflow::app
