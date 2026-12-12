// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/plugin_settings_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <string>

namespace evenflow::app {

// The plugins page of the settings window (UI-10): the folders that are
// scanned with their switches, a button to add a folder, Rescan and Clean
// rescan with a line saying whether a scan runs, and the plugin files disabled
// for crashing the scan, each with a button to enable it again (PLG-1 to
// PLG-3), and how plugins are spread over Sandbox processes: a mode choice and
// a switch on each plugin found to run it alone (PLG-10). It only draws what PluginSettingsModel holds and forwards the
// user's clicks to it; it never opens a dialog but the folder chooser, and
// says what went wrong in a line of its own.
class PluginSettingsPage final : public juce::Component, private juce::Timer {
public:
    explicit PluginSettingsPage(PluginSettingsModel& model);
    ~PluginSettingsPage() override;

    PluginSettingsPage(const PluginSettingsPage&) = delete;
    PluginSettingsPage& operator=(const PluginSettingsPage&) = delete;
    PluginSettingsPage(PluginSettingsPage&&) = delete;
    PluginSettingsPage& operator=(PluginSettingsPage&&) = delete;

    // Draws the model again: after it changed from outside, as when a scan
    // landed. The page does this by itself when a scan starts or ends.
    void refresh();

    void resized() override;

    static constexpr int preferred_width = 760;
    static constexpr int preferred_height = 560;

private:
    class Content;

    void timerCallback() override;
    void update_status();
    void choose_folder();
    void say(const std::string& message);
    // Runs `action`, which returns what to tell the user; no exception gets
    // out into JUCE.
    template <class Action>
    void act(Action&& action);

    PluginSettingsModel& model_;
    juce::TextButton add_{"Add folder..."};
    juce::TextButton rescan_{"Rescan"};
    juce::TextButton clean_{"Clean rescan"};
    juce::Label help_;
    juce::Label status_;
    double progress_ = -1.0; // indeterminate
    juce::ProgressBar bar_{progress_};
    juce::Viewport view_;
    std::unique_ptr<Content> content_;
    juce::Label note_;
    std::unique_ptr<juce::FileChooser> chooser_;
    bool was_scanning_ = false;
};

// A window of its own for the page, not a dialog: it does not block the main
// window or playback. Closing it only hides it. Keys the window does not use
// go to `keys`, so Space still plays and stops from here.
class PluginSettingsWindow final : public juce::DocumentWindow {
public:
    PluginSettingsWindow(PluginSettingsModel& model, juce::KeyListener* keys);

    void closeButtonPressed() override { setVisible(false); }
    PluginSettingsPage& page() { return *page_; }

private:
    PluginSettingsPage* page_ = nullptr;
};

} // namespace evenflow::app
