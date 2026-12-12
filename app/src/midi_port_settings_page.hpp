// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/midi_port_settings_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <string>

namespace evenflow::app {

// The MIDI ports page of the settings window (SYNC-3, SYNC-4): every input and
// output port with its Track and Sync switches and a timing offset in
// milliseconds. It only draws what MidiPortSettingsModel holds and forwards
// the user's changes to it, and says what went wrong in a line of its own.
class MidiPortSettingsPage final : public juce::Component {
public:
    explicit MidiPortSettingsPage(MidiPortSettingsModel& model);
    ~MidiPortSettingsPage() override;

    MidiPortSettingsPage(const MidiPortSettingsPage&) = delete;
    MidiPortSettingsPage& operator=(const MidiPortSettingsPage&) = delete;
    MidiPortSettingsPage(MidiPortSettingsPage&&) = delete;
    MidiPortSettingsPage& operator=(MidiPortSettingsPage&&) = delete;

    // Draws the model again, after the ports changed.
    void refresh();

    void resized() override;

    static constexpr int preferred_width = 720;
    static constexpr int preferred_height = 420;

private:
    class Content;

    void say(const std::string& message);
    // Runs `action`, which returns what to tell the user; no exception gets
    // out into JUCE.
    template <class Action>
    void act(Action&& action);

    MidiPortSettingsModel& model_;
    juce::Label help_;
    juce::Viewport view_;
    std::unique_ptr<Content> content_;
    juce::Label note_;
};

// A window of its own for the page, not a dialog. Closing it only hides it.
// Keys the window does not use go to `keys`, so Space still plays and stops.
class MidiPortSettingsWindow final : public juce::DocumentWindow {
public:
    MidiPortSettingsWindow(MidiPortSettingsModel& model, juce::KeyListener* keys);

    void closeButtonPressed() override { setVisible(false); }
    MidiPortSettingsPage& page() { return *page_; }

private:
    MidiPortSettingsPage* page_ = nullptr;
};

} // namespace evenflow::app
