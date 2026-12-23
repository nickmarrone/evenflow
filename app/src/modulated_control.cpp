// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modulated_control.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include <algorithm>

namespace evenflow::app {

bool show_modulation(juce::Label& now, const ControlModulation& modulation, const NowText& text)
{
    const bool was_visible = now.isVisible();
    // While a hand holds the control, it says itself where it is, and Release needs the room.
    now.setVisible(modulation.any() && !modulation.held);
    now.setColour(juce::Label::textColourId, parts::to_juce(look::ink));
    now.setTooltip(modulation.driven ? "The value now, as a Range mapping sets it"
                                     : "The value now, as its modulation moves it");
    if (modulation.any()) {
        now.setText(modulation.now ? text(*modulation.now) : juce::String("~"),
                    juce::dontSendNotification);
    }
    return now.isVisible() != was_visible;
}

bool show_modulation(ValueSlider& control, juce::Label& now, const ControlModulation& modulation,
                     const NowText& text)
{
    const bool changed = show_modulation(now, modulation, text);
    // The Range from end to end, dashed while a hand holds the control; or hatched from
    // where the control is to where Offsets have moved it.
    ValueSlider::Shown mark;
    if (modulation.any()) {
        mark.now = now.getText();
        mark.source = modulation.sources.empty() ? look::Source::note
                                                 : modulation.sources.front().kind;
    }
    if (modulation.driven) {
        mark.kind = modulation.held ? look::Mark::held : look::Mark::range;
        mark.from = control.valueToProportionOfLength(modulation.low);
        mark.to = control.valueToProportionOfLength(modulation.high);
    } else if (modulation.lane_at) {
        mark.kind = look::Mark::lane;
        mark.from = control.valueToProportionOfLength(*modulation.lane_at);
        mark.to = mark.from;
    } else if (modulation.modulated && modulation.now) {
        mark.kind = look::Mark::offset;
        mark.from = control.valueToProportionOfLength(control.getValue());
        mark.to = control.valueToProportionOfLength(*modulation.now);
    }
    control.set_mark(mark);
    return changed;
}

ModulatedControl::ModulatedControl(const juce::String& map_text) : map(map_text)
{
    now.setJustificationType(juce::Justification::centredRight);
}

void ModulatedControl::place(juce::Component& control, juce::Rectangle<int> area)
{
    map.setBounds(area);
    if (tag.isVisible()) {
        tag.setBounds(area.removeFromRight(std::min(tag.wanted_width(), area.getWidth() / 2)));
    }
    control.setBounds(area);
}

} // namespace evenflow::app
