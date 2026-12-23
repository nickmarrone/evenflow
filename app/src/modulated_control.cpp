// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modulated_control.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include <algorithm>

namespace evenflow::app {

bool show_modulation(juce::Component& control, juce::Label& now,
                     const ControlModulation& modulation, const NowText& text)
{
    const bool was_visible = now.isVisible();
    const bool driven = modulation.driven;
    now.setVisible(modulation.any());
    now.setColour(juce::Label::textColourId, parts::to_juce(look::ink));
    now.setTooltip(driven ? "The value now, as a Range mapping sets it in place of the control"
                          : "The value now, as its modulation moves it");
    if (modulation.any()) {
        now.setText(modulation.now ? text(*modulation.now) : juce::String("~"),
                    juce::dontSendNotification);
    }
    control.setEnabled(!driven);
    return now.isVisible() != was_visible;
}

bool show_modulation(ValueSlider& control, juce::Label& now, const ControlModulation& modulation,
                     const NowText& text)
{
    const bool changed =
        show_modulation(static_cast<juce::Component&>(control), now, modulation, text);
    // Hatched from where the control is to where Offsets have moved it, or the hollow
    // handle of a Range at what it sets.
    ValueSlider::Shown mark;
    if (modulation.any()) {
        mark.now = now.getText();
    }
    if (modulation.any() && modulation.now) {
        const double at = control.valueToProportionOfLength(*modulation.now);
        mark = {.kind = modulation.driven ? look::Mark::range : look::Mark::offset,
                .source = modulation.sources.empty() ? look::Source::note : modulation.sources.front().kind,
                .from = modulation.driven ? at : control.valueToProportionOfLength(control.getValue()),
                .to = at,
                .now = now.getText()};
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
