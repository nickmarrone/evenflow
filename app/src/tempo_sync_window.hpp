// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "tool_window.hpp"

#include <evenflow/app/tempo_sync_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <string>
#include <vector>

namespace evenflow::app {

// *Tempo sync* (SYNC-19 to 22): whether it is on, with whom, and how playing starts.
class TempoSyncPage final : public juce::Component, private juce::Timer {
public:
    explicit TempoSyncPage(TempoSyncModel& model);

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override { look(); }
    void look();

    TempoSyncModel& model_;
    juce::ToggleButton on_{"On"};
    juce::Label others_;
    juce::ToggleButton together_{"Start and stop together"};
    juce::Label together_about_{{}, "Play and Stop work for all"};
    juce::Label starts_caption_{{}, "Starts on every"};
    ChoiceBox starts_;
    juce::Label starts_about_{{}, "that all of them share"};
    juce::Label tempo_;
    juce::Label held_{{}, "The Timeline's tempo changes rest until"};
    juce::TextButton release_{"Release"};
    juce::Label message_;
    std::vector<TempoSyncModel::Quantum> quanta_;
};

using TempoSyncWindow = ToolWindow<TempoSyncPage>;

} // namespace evenflow::app
