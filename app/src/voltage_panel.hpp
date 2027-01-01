// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"

#include <evenflow/app/voltage_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <string>

namespace evenflow::app {

// Recording a voltage (REC-40 to REC-42): opened from the menu of an output's jack. Escape, or a
// click elsewhere in the window, closes it; what is armed stays so.
//
// The models must outlive it.
class VoltagePanel final : public juce::Component, private juce::Timer {
public:
    VoltagePanel(ProjectSession& session, ModulationModel& modulation);
    ~VoltagePanel() override;
    VoltagePanel(const VoltagePanel&) = delete;
    VoltagePanel& operator=(const VoltagePanel&) = delete;
    VoltagePanel(VoltagePanel&&) = delete;
    VoltagePanel& operator=(VoltagePanel&&) = delete;

    static constexpr int width = 440;
    static constexpr int height = 236;

    // Told why something was not done.
    std::function<void(const std::string&)> on_message;

    void open(const engine::ModulationSource& output, const ModulationModel::Target& target);
    void close();

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    void timerCallback() override;
    void mouseDown(const juce::MouseEvent& event) override; // anywhere in the window
    void look();
    void done(const std::string& message);

    VoltageModel model_;
    std::vector<std::string> into_names_;
    juce::Label title_;
    juce::Label as_caption_{{}, "Record it as"};
    std::array<juce::TextButton, 3> as_;
    juce::Label into_caption_{{}, "into"};
    ChoiceBox into_;
    juce::Label about_;
    juce::Label fast_{{}, "Faster than the points of CV: choose Audio, and it is recorded in volts."};
    juce::Label copies_caption_{{}, "Copies"};
    std::array<juce::TextButton, 2> copies_;
    juce::Label copies_about_{{}, "a copy of the module for each note that sounds"};
    juce::Label mono_;
    juce::ToggleButton armed_{"Armed"};
    juce::Component::SafePointer<juce::Component> had_focus_;
};

} // namespace evenflow::app
