// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// A drag of a value (UI-21): what is dragged moves from where it is, as far as the pointer
// does, and a tenth as far while Shift is held, which can change on the way.
class FineDrag {
public:
    static constexpr float fine = 0.1f;

    // At the press: `place` is where what is dragged is.
    void start(const juce::MouseEvent& press, juce::Point<float> place)
    {
        pointer_ = press.position;
        place_ = place;
    }
    // It has moved by itself since.
    void shift(juce::Point<float> by) { place_ += by; }
    // At each move: where it is now.
    juce::Point<float> move(const juce::MouseEvent& event, bool can_be_fine = true)
    {
        const float share = can_be_fine && event.mods.isShiftDown() ? fine : 1.0f;
        place_ += (event.position - pointer_) * share;
        pointer_ = event.position;
        return place_;
    }

private:
    juce::Point<float> pointer_;
    juce::Point<float> place_;
};

} // namespace evenflow::app
