// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"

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

// The Scope (TOOL-61 to TOOL-65): up to four CV signals over time, over the window. The user
// moves it by its head, and it stays open while they work beside it.
class ScopePanel final : public juce::Component, private juce::Timer {
public:
    // `outputs` tells the names of the Hardware CV outs.
    ScopePanel(ProjectSession& session, engine::Engine& engine, ModulationModel& modulation,
               std::function<std::vector<std::string>()> outputs);
    ~ScopePanel() override;
    ScopePanel(const ScopePanel&) = delete;
    ScopePanel& operator=(const ScopePanel&) = delete;
    ScopePanel(ScopePanel&&) = delete;
    ScopePanel& operator=(ScopePanel&&) = delete;

    static constexpr int width = 640;
    static constexpr int height = 296;

    std::function<void(bool open)> on_open;

    void open(bool on);
    // *Show in Scope*, which opens it.
    void show(const engine::ScopeSignal& signal);
    // A jack is over it, and would be shown (TOOL-62).
    void offer(bool on);
    // Back onto the window that it is over, if that is smaller now.
    void keep_in_sight();

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    bool keyPressed(const juce::KeyPress& key) override;

    struct Label { // of a signal
        std::string tag;
        std::string name;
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
    [[nodiscard]] Label label_of(const engine::ScopeSignal& signal) const;
    // "1.62 V", "on", "G4 +3".
    [[nodiscard]] std::string value_of(std::size_t trace, double volts) const;
    [[nodiscard]] std::vector<std::pair<juce::String, engine::ScopeSpan>> spans() const;

    ProjectSession& session_;
    ModulationModel& modulation_;
    CvPatchModel patch_;
    std::function<std::vector<std::string>()> outputs_;
    ScopeWatch watch_;
    ChoiceBox span_;
    ChoiceBox volts_;
    ChoiceBox starts_;
    juce::TextButton hold_{"Hold"};
    juce::TextButton close_;
    juce::Label reading_;
    std::unique_ptr<Picture> picture_;
    std::array<std::unique_ptr<Row>, engine::scope_traces> rows_;
    std::array<std::optional<Label>, engine::scope_traces> labels_;
    std::array<bool, engine::scope_traces> as_note_{};
    bool offered_ = false;
    bool placed_ = false;
    int ticks_ = 0;
    juce::Point<int> grabbed_;
};

} // namespace evenflow::app
