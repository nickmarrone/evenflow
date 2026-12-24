// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_session.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>

namespace evenflow::app {

// The menu beside Record (UI-143): how it records, and Disarm all. Escape, or a click
// elsewhere, closes it.
class RecordPanel final : public juce::Component, private juce::Timer {
public:
    explicit RecordPanel(ProjectSession& session);
    ~RecordPanel() override;
    RecordPanel(const RecordPanel&) = delete;
    RecordPanel& operator=(const RecordPanel&) = delete;
    RecordPanel(RecordPanel&&) = delete;
    RecordPanel& operator=(RecordPanel&&) = delete;

    static constexpr int width = 288;
    static constexpr int height = 286;

    std::function<void()> on_closed;

    void open();
    void close();

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    void timerCallback() override;
    void show_state();
    void mouseDown(const juce::MouseEvent& event) override; // anywhere in the window

    ProjectSession& session_;
    juce::Label title_{{}, "Record"};
    juce::Label armed_;
    juce::Label count_in_{{}, "Count-in"};
    std::array<juce::TextButton, engine::RecordSettings::count_ins.size()> count_ins_;
    juce::Label count_in_help_{{}, "Bars, before it starts from standing"};
    juce::Label length_{{}, "Record length"};
    std::array<juce::TextButton, engine::RecordSettings::slot_lengths.size()> lengths_;
    juce::Label length_help_{{}, "Bars, of a clip that is recorded in the Grid"};
    juce::ToggleButton punches_{"Punch"};
    juce::Label punches_help_{{}, "Only inside the loop range"};
    juce::ToggleButton adds_notes_{"Add notes"};
    juce::Label adds_notes_help_{{}, "To the clips there, on MIDI Tracks"};
    juce::TextButton disarm_{"Disarm all"};
    juce::Component::SafePointer<juce::Component> had_focus_;
};

} // namespace evenflow::app
