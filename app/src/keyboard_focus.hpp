// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// Something to press, move, choose from or type in.
[[nodiscard]] inline bool is_control(const juce::Component& component)
{
    return dynamic_cast<const juce::Button*>(&component) != nullptr
           || dynamic_cast<const juce::Slider*>(&component) != nullptr
           || dynamic_cast<const juce::ComboBox*>(&component) != nullptr;
}

// A click leaves the keys where they are, so that the arrows go on in the Grid after a
// button is pressed with the mouse. Tab still goes to a control (UI-64), but not to what
// only holds others.
inline void keep_focus_away(juce::Component& component)
{
    component.setWantsKeyboardFocus(is_control(component));
    component.setMouseClickGrabsKeyboardFocus(false);
}

} // namespace evenflow::app
