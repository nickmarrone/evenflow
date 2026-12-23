// SPDX-License-Identifier: AGPL-3.0-or-later

#include "settings_pages.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

SettingsPages::SettingsPages(std::unique_ptr<AudioSettingsPage> audio,
                             std::unique_ptr<MidiPortSettingsPage> midi,
                             std::unique_ptr<PluginSettingsPage> plugins,
                             std::unique_ptr<GeneralSettingsPage> general,
                             std::function<void()> update_midi_ports)
    : TabbedComponent(juce::TabbedButtonBar::TabsAtTop),
      audio_(audio.get()),
      midi_(midi.get()),
      update_midi_ports_(std::move(update_midi_ports))
{
    // As large as the largest page wants.
    const int width = std::max({audio->getWidth(), midi->getWidth(), plugins->getWidth()});
    const int height = std::max({audio->getHeight(), midi->getHeight(), plugins->getHeight()});
    const auto colour =
        parts::to_juce(look::ground);
    addTab("Audio", colour, audio.release(), true);
    addTab("MIDI", colour, midi.release(), true);
    addTab("Plugins", colour, plugins.release(), true);
    addTab("General", colour, general.release(), true);
    // JUCE leaves them out of what Tab goes to.
    getTabbedButtonBar().setFocusContainerType(FocusContainerType::none);
    for (int tab = 0; tab < getNumTabs(); ++tab) {
        getTabbedButtonBar().getTabButton(tab)->setWantsKeyboardFocus(true);
    }
    setSize(width, height + getTabBarDepth());
}

void SettingsPages::hidden()
{
    audio_->stop_calibrating();
}

void SettingsPages::currentTabChanged(int, const juce::String&)
{
    const auto* const shown = getCurrentContentComponent();
    if (shown != audio_) {
        hidden();
    }
    if (shown == midi_) {
        update_midi_ports_();
        midi_->refresh();
    }
}

} // namespace evenflow::app
