// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "tool_window.hpp"

#include <evenflow/app/parameter_panel_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace evenflow::app {

// The generic parameter panel (PLG-20): a search field over a list of the
// plugin's parameters, each with a slider for its value (UI-21). It only draws
// what ParameterPanelModel holds and forwards the edits; the model decides what
// is listed and what is sent. Not the plugin's own editor (PLG-30).
//
// The model must outlive the panel.
class ParameterPanel final : public juce::Component, private juce::ListBoxModel {
public:
    static constexpr int preferred_width = 520;
    static constexpr int preferred_height = 520;

    explicit ParameterPanel(ParameterPanelModel& model);
    ~ParameterPanel() override;

    ParameterPanel(const ParameterPanel&) = delete;
    ParameterPanel& operator=(const ParameterPanel&) = delete;
    ParameterPanel(ParameterPanel&&) = delete;
    ParameterPanel& operator=(ParameterPanel&&) = delete;

    void resized() override;

    // Looks at the model again: after it was opened, or the search or the
    // values changed.
    void update();
    // Follows what modulation does, and whether a Source is picked to map: to be
    // called several times a second while the panel shows.
    void follow();

    // The row of one parameter; only parameter_panel.cpp knows it.
    class Row;

private:
    int getNumRows() override;
    juce::String getNameForRow(int row) override;
    void paintListBoxItem(int, juce::Graphics&, int, int, bool) override {}
    juce::Component* refreshComponentForRow(int row, bool selected,
                                            juce::Component* existing) override;
    // Sends a value, and shows why it could not be.
    void edited(std::uint32_t id, double value, Gesture gesture);
    void mapped(std::uint32_t id);
    // Shows what a change of what is chosen came to.
    void chose(const std::string& message);
    void show_choice();

    ParameterPanelModel& model_;
    ParameterPanelModel::View view_;
    juce::TextEditor search_;
    juce::TextButton refresh_{"Refresh"};
    juce::ToggleButton show_all_{"Show all"};
    juce::ToggleButton add_touched_{"Add touched"};
    juce::Label said_;
    juce::ListBox list_{"Parameters", this};
};

using ParameterWindow = ToolWindow<ParameterPanel>;

} // namespace evenflow::app
