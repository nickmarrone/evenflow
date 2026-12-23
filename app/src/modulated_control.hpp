// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "source_tags.hpp"
#include "value_slider.hpp"

#include <evenflow/app/control_modulation.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace evenflow::app {

// Says what is shown of a control's value now, from its ControlModulation::now.
using NowText = std::function<juce::String(double)>;

// Marks a control that has Amounts (MOD-6), and the label beside it that shows
// its value moving: one colour for a value that Offsets move, and another, with
// the control disabled, for one that a Range mapping sets (MOD-5). Without
// either, the label is hidden; until the engine has played it, it shows "~".
// True when the label came or went, so that its room has to be laid out again.
bool show_modulation(juce::Component& control, juce::Label& now,
                     const ControlModulation& modulation, const NowText& text);
// The same for a slider, whose track takes the colour too.
bool show_modulation(ValueSlider& control, juce::Label& now, const ControlModulation& modulation,
                     const NowText& text);

// What every control a mapping can reach has beside it: the label of its value
// now, the tag of what moves it (UI-92), and the button that covers it while a Source is picked to map (MOD-10),
// which maps it. The view adds them, names them and lays them out.
struct ModulatedControl {
    explicit ModulatedControl(const juce::String& map_text = "Map here");

    juce::Label now;
    SourceTag tag;
    MapButton map;

    // Shows `modulation` on `control`, and the button while `mappable`. True
    // when the label came or went.
    template <class Control>
    bool show(Control& control, const ControlModulation& modulation, const NowText& text,
              bool mappable, const std::string& voices = {})
    {
        map.offer(mappable, voices);
        const bool tagged = tag.show(modulation);
        return show_modulation(control, now, modulation, text) || tagged;
    }
    // Lays the control out in `area`, the tag at its right end while there is one, and the
    // button over both.
    void place(juce::Component& control, juce::Rectangle<int> area);
};

} // namespace evenflow::app
