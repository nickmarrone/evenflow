// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modulated_control.hpp"

#include "keyboard_focus.hpp"

namespace evenflow::app {

bool show_modulation(juce::Component& control, juce::Label& now,
                     const ControlModulation& modulation, const NowText& text)
{
    const bool was_visible = now.isVisible();
    const bool driven = modulation.driven;
    now.setVisible(modulation.any());
    now.setColour(juce::Label::textColourId, driven ? juce::Colours::violet : juce::Colours::cyan);
    now.setTooltip(driven ? "The value now, as a Range mapping sets it in place of the control"
                          : "The value now, as its modulation moves it");
    if (modulation.any()) {
        now.setText(modulation.now ? text(*modulation.now) : juce::String("~"),
                    juce::dontSendNotification);
    }
    control.setEnabled(!driven);
    control.setAlpha(driven ? 0.55f : 1.0f);
    return now.isVisible() != was_visible;
}

bool show_modulation(ValueSlider& control, juce::Label& now, const ControlModulation& modulation,
                     const NowText& text)
{
    const bool changed =
        show_modulation(static_cast<juce::Component&>(control), now, modulation, text);
    control.setColour(juce::Slider::trackColourId,
                      modulation.driven      ? juce::Colours::darkviolet
                      : modulation.modulated ? juce::Colours::darkcyan
                                             : control.getLookAndFeel().findColour(
                                                   juce::Slider::trackColourId));
    return changed;
}

ModulatedControl::ModulatedControl(const juce::String& map_text) : map(map_text)
{
    now.setJustificationType(juce::Justification::centredRight);
    map.setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
    keep_focus_away(map);
    map.setVisible(false);
}

} // namespace evenflow::app
