// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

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
    static constexpr int preferred_width = 440;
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

    // The row of one parameter; only parameter_panel.cpp knows it.
    class Row;

private:
    int getNumRows() override;
    void paintListBoxItem(int, juce::Graphics&, int, int, bool) override {}
    juce::Component* refreshComponentForRow(int row, bool selected,
                                            juce::Component* existing) override;
    // Sends a value, and shows why it could not be.
    void edited(std::uint32_t id, double value);

    ParameterPanelModel& model_;
    ParameterPanelModel::View view_;
    juce::TextEditor search_;
    juce::TextButton refresh_{"Refresh"};
    juce::Label said_;
    juce::ListBox list_{"Parameters", this};
};

// A window of its own for the panel, not a dialog: it does not block the main
// window or playback. Closing it only hides it.
class ParameterWindow final : public juce::DocumentWindow {
public:
    explicit ParameterWindow(ParameterPanelModel& model);

    // Shows the plugin of `device`, under `title`.
    void show_for(ParameterPanelModel& model, engine::DeviceId device, const std::string& title);

    void closeButtonPressed() override { setVisible(false); }

private:
    ParameterPanel* panel_ = nullptr;
};

} // namespace evenflow::app
