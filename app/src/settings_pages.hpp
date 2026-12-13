// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "audio_settings_page.hpp"
#include "general_settings_page.hpp"
#include "midi_port_settings_page.hpp"
#include "plugin_settings_page.hpp"
#include "tool_window.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace evenflow::app {

// What the settings window holds (UI-10): a page each for audio, MIDI, plugins
// and general options, on tabs.
class SettingsPages final : public juce::TabbedComponent {
public:
    // `update_midi_ports` tells the MIDI page's model which ports there are;
    // called each time that page comes up, since the audio page names them.
    SettingsPages(std::unique_ptr<AudioSettingsPage> audio,
                  std::unique_ptr<MidiPortSettingsPage> midi,
                  std::unique_ptr<PluginSettingsPage> plugins,
                  std::unique_ptr<GeneralSettingsPage> general,
                  std::function<void()> update_midi_ports);

    // The user can no longer see the page: ends what only makes sense in
    // sight, the calibration of a CV output.
    void hidden();

private:
    void currentTabChanged(int index, const juce::String& name) override;

    // The tabs own the pages.
    AudioSettingsPage* const audio_;
    MidiPortSettingsPage* const midi_;
    std::function<void()> update_midi_ports_;
};

using SettingsWindow = ToolWindow<SettingsPages>;

} // namespace evenflow::app
