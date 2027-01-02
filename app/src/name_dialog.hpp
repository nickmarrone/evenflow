// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>

namespace evenflow::app {

// Asks for a name in a window of its own. `taken` is called with it, without blanks around it,
// unless the user cancels or `owner` is gone by then.
struct NameQuestion {
    juce::String title;   // "Save Preset"
    juce::String message; // "The name of the preset:"
    juce::String field;   // what a screen reader calls it: "Preset name"
    juce::String button;  // "Save"
    juce::String now{};   // what stands there first
};
void ask_name(juce::Component& owner, const NameQuestion& question,
              std::function<void(const std::string&)> taken);

} // namespace evenflow::app
