// SPDX-License-Identifier: AGPL-3.0-or-later

#pragma once

#include "one_off.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// Keeps the keys somewhere (UI-64). A control that has them can hide, grey out or be made
// anew by what it did, and then nothing has them: Tab would start over. They go to the control
// that is nearest to where they were, but never into a field, where Space would no
// longer play.
class FocusKeeper final : private juce::FocusChangeListener, private juce::Timer {
public:
    FocusKeeper();
    ~FocusKeeper() override;
    FocusKeeper(const FocusKeeper&) = delete;
    FocusKeeper& operator=(const FocusKeeper&) = delete;
    FocusKeeper(FocusKeeper&&) = delete;
    FocusKeeper& operator=(FocusKeeper&&) = delete;

private:
    void globalFocusChanged(juce::Component* focused) override;
    void timerCallback() override;

    juce::Component::SafePointer<juce::Component> window_; // where the keys were last
    juce::Rectangle<int> at_;                              // and where in it
    OneOff returns_{"the keys go back to a control"};
};

} // namespace evenflow::app
