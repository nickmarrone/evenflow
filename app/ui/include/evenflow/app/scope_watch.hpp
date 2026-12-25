// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/scope_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/scope_feed.hpp>
#include <evenflow/engine/scope_settings.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace evenflow::app {

// What the Scope shows and what it is set to: asks the engine for the Project's signals, but
// only while the panel is open (TOOL-65), and gives them to the picture. Nothing here is an
// undo step.
//
// UI thread only. The editor and the engine must outlive it.
class ScopeWatch {
public:
    ScopeWatch(ProjectEditor& editor, engine::Engine& engine);
    ~ScopeWatch();
    ScopeWatch(const ScopeWatch&) = delete;
    ScopeWatch& operator=(const ScopeWatch&) = delete;
    ScopeWatch(ScopeWatch&&) = delete;
    ScopeWatch& operator=(ScopeWatch&&) = delete;

    // The panel opens or closes. It begins with nothing.
    void open(bool on);
    [[nodiscard]] bool is_open() const noexcept { return open_; }
    // As often as the picture is drawn. Reads the Project's settings too, so that an edit, or
    // an undo that brings a signal back, is seen.
    void tick();

    // *Show in Scope* (TOOL-62): the trace it has now. That is the one it had, or the first
    // that is free, or else the last that does not follow what is selected.
    std::size_t show(const engine::ScopeSignal& signal);
    void show(std::size_t trace, const engine::ScopeSignal& signal); // on that one
    void clear(std::size_t trace);
    // That trace shows whatever is selected. None: they all stay.
    void follow(const std::optional<std::size_t>& trace);
    // What is selected now, if it has a signal. What was before stays until something has.
    void select(const std::optional<engine::ScopeSignal>& signal);

    void set_as_notes(std::size_t trace, bool on);
    void set_fitted(bool on);
    void set_span(const engine::ScopeSpan& span);
    void set_trigger(const std::optional<engine::ScopeTrigger>& trigger);

    // ---- Groups (TOOL-72): signals that are looked at together, under a name ----
    [[nodiscard]] const engine::ScopeGroups& groups() const;
    void show_group(std::size_t group);
    // An empty one, or a copy of the one that shows, which then shows. Not past the most there
    // can be.
    void add_group(bool copy = false);
    void rename_group(const std::string& name);
    void remove_group(); // the one that shows, unless it is the last

    // Of the group that shows.
    [[nodiscard]] const engine::ScopeSettings& settings() const;
    // Whether there is something to show on it: undo can take a signal away for a while.
    [[nodiscard]] bool shows(std::size_t trace) const;
    [[nodiscard]] ScopeModel& picture() noexcept { return picture_; }
    [[nodiscard]] const ScopeModel& picture() const noexcept { return picture_; }

private:
    void change(engine::ScopeSettings settings);
    void change(engine::ScopeGroups groups);
    void follow_settings();

    ProjectEditor& editor_;
    engine::Engine& engine_;
    ScopeModel picture_{48'000.0};
    bool open_ = false;
    std::optional<engine::ScopeSignal> selected_{};
    engine::ScopeSignals watched_{};
    // The parts from this number on have those signals; the traces begin anew with the first.
    std::uint32_t number_ = 0;
    std::array<bool, engine::scope_traces> anew_{};
    engine::ScopePart part_{};
};

// What a pitch in volts is called, with how far it is off, in cents: "C4", "D#4 +12" (TOOL-61).
[[nodiscard]] std::string note_of_volts(double volts);

} // namespace evenflow::app
