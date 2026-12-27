// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The commands of the Edit menu that are for what is selected (PRJ-42, TED-1 to TED-17):
// whether there is anything for each of them, and what it does with it. What that is goes by
// the part of the window that was clicked last. Without a window: that is an EditWindow.

#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/project.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

class ProjectSession;
struct OpenProjectModels;

enum class Edit : std::uint8_t {
    copy,
    cut,
    paste,
    duplicate,
    remove,
    split,
    crossfade,
    reverse,
    dismiss_dropout_marks,
    consolidate,
    take_tempo,
    crop,
    insert_time,
    remove_time,
    quantize,
    next_take,
    previous_take,
    remove_unused_takes,
    arm,
    loop_range, // to what is selected
};

// What the commands ask of the window.
class EditWindow {
public:
    // The part that was clicked last. Of the Timeline its clips, with a time selection, and its
    // take rows; the rest of it goes with the Grid, whose tracks it shows.
    enum class Part : std::uint8_t { grid, clips, takes, chain, modulation, other };

    [[nodiscard]] virtual Part part() const = 0;
    // The Timeline is chosen, and not the Grid; and it is in sight, with nothing over it.
    [[nodiscard]] virtual bool timeline_chosen() const = 0;
    [[nodiscard]] virtual bool timeline_shows() const = 0;
    // Of the CV tab: the strip that is outlined, or the module whose settings show.
    [[nodiscard]] virtual std::optional<engine::ModulatorId> module_selected() const = 0;

    // Why a command did nothing, or nothing when it did, where that part says so.
    virtual void say(Part part, const std::string& message) = 0;
    // What only the part itself can do with what is selected in it.
    virtual void duplicate(Part part) = 0;
    virtual void remove(Part part) = 0;
    // Something was pasted, or why it was not.
    virtual void pasted(const std::string& message) = 0;
    // A fault, for the log.
    virtual void log(const std::string& fault) = 0;

    // The clip that the Clip tab shows.
    [[nodiscard]] virtual bool can_crop_clip() const = 0;
    virtual void crop_clip() = 0;
    [[nodiscard]] virtual bool can_quantize_clip() const = 0;
    virtual void quantize_clip() = 0;

protected:
    ~EditWindow() = default;
};

// UI thread only. All it is given must outlive it.
class EditCommands {
public:
    EditCommands(ProjectSession& session, OpenProjectModels& open, EditWindow& window)
        : session_(session), open_(open), window_(window)
    {
    }

    // Whether the command can be chosen now.
    [[nodiscard]] bool can(Edit edit) const;
    // What Paste would paste, such as "Track"; empty if there is nothing.
    [[nodiscard]] std::string pastes() const;

    // Does it, or says why not. False for Duplicate and Delete of what is selected in the Grid:
    // that is the Grid's, which takes them from the keyboard only while it has the keys.
    bool perform(Edit edit);

    // Those of the take rows, wherever the keys are.
    void copy_take();

private:
    using Part = EditWindow::Part;

    [[nodiscard]] bool clips_selected() const;
    [[nodiscard]] bool time_selected() const;
    [[nodiscard]] bool slot_selected() const; // a clip of the Grid
    [[nodiscard]] bool can_copy() const;
    [[nodiscard]] bool grid_has_some() const; // a clip, tracks or a Scene, in sight
    [[nodiscard]] std::vector<engine::TrackId> tracks() const;

    void copy();
    void cut();
    void paste();
    void loop_range();
    void consolidate();
    void say(const std::string& message) { window_.say(Part::grid, message); }

    ProjectSession& session_;
    OpenProjectModels& open_;
    EditWindow& window_;
};

} // namespace evenflow::app
