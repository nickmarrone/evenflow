// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// Space plays and stops from wherever the user last clicked, so a click on a
// control that has no use for keys does not make it take them.
inline void keep_focus_away(juce::Component& component)
{
    component.setWantsKeyboardFocus(false);
    component.setMouseClickGrabsKeyboardFocus(false);
}

} // namespace evenflow::app
