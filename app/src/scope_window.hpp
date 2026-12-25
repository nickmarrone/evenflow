// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "name_field.hpp"
#include "tool_window.hpp"

#include <evenflow/app/cv_patch_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/scope_watch.hpp>
#include <evenflow/engine/engine.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The Scope (TOOL-61 to TOOL-65, TOOL-72): up to four CV signals over time, of any tracks, in
// a window of its own that stays open while the user works. Signals that belong together are a
// group with a name.
class ScopePage final : public juce::Component, private juce::Timer {
public:
    // `outputs` tells the names of the Hardware CV outs.
    ScopePage(ProjectSession& session, engine::Engine& engine, ModulationModel& modulation,
               std::function<std::vector<std::string>()> outputs);
    ~ScopePage() override;
    ScopePage(const ScopePage&) = delete;
    ScopePage& operator=(const ScopePage&) = delete;
    ScopePage(ScopePage&&) = delete;
    ScopePage& operator=(ScopePage&&) = delete;

    static constexpr int width = 820;
    static constexpr int height = 420;
    static constexpr int least_width = 660;
    static constexpr int least_height = 300;

    // The window opens or closes.
    void open(bool on);
    // *Show in Scope*.
    void show(const engine::ScopeSignal& signal);
    // A jack is over it, and would be shown (TOOL-62).
    void offer(bool on);

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    struct Label { // of a signal
        std::string tag;
        std::string name;
        std::string track{}; // that it is of, or the Project
        look::Source kind = look::Source::note;
        bool gate = false;
        bool pitch = false;
    };

private:
    class Picture;
    class Row;

    void timerCallback() override;
    void refresh();
    void show_row_menu(std::size_t trace);
    void show_group_menu();
    void rename_group();
    // Every output of every module, under its track.
    [[nodiscard]] juce::PopupMenu signals_menu(std::size_t trace);
    void put(std::size_t trace, const engine::ScopeSignal& signal);
    // "L1", or "L1, trace 2" where another trace has that tag as well.
    [[nodiscard]] juce::String short_name(std::size_t trace) const;
    [[nodiscard]] Label label_of(const engine::ScopeSignal& signal) const;
    // "1.62 V", "on", "G4 +3".
    [[nodiscard]] std::string value_of(std::size_t trace, double volts) const;
    [[nodiscard]] std::vector<std::pair<juce::String, engine::ScopeSpan>> spans() const;

    ProjectSession& session_;
    ModulationModel& modulation_;
    CvPatchModel patch_;
    std::function<std::vector<std::string>()> outputs_;
    ScopeWatch watch_;
    ChoiceBox group_;
    NameField group_name_; // over it, while the user types
    juce::TextButton add_group_{"+"};
    juce::TextButton group_menu_;
    ChoiceBox span_;
    ChoiceBox volts_;
    ChoiceBox starts_;
    juce::TextButton hold_{"Hold"};
    juce::Label reading_;
    std::unique_ptr<Picture> picture_;
    std::array<std::unique_ptr<Row>, engine::scope_traces> rows_;
    std::array<std::optional<Label>, engine::scope_traces> labels_;
    bool offered_ = false;
    int ticks_ = 0;
};

using ScopeWindow = ToolWindow<ScopePage>;

} // namespace evenflow::app
