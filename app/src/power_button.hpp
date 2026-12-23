// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// The round switch of a Device or a Modulator, lit while it is on. The model says when it is.
class PowerButton final : public juce::Button {
public:
    explicit PowerButton(const juce::String& name) : juce::Button(name)
    {
        setTitle(name + " on");
        setClickingTogglesState(false);
        setToggleable(true);
    }

private:
    void paintButton(juce::Graphics& g, bool over, bool) override
    {
        auto style =
            look::card(getToggleState() ? look::CardState::on : look::CardState::off).power;
        const auto circle = getLocalBounds().toFloat().withSizeKeepingCentre(14.0F, 14.0F);
        if (over) {
            style.outline = look::ink;
        }
        parts::paint_shape(g, circle, style, circle.getHeight() / 2.0F);
        if (style.sign_colour) {
            g.setColour(parts::to_juce(*style.sign_colour));
            g.fillRect(juce::Rectangle<float>(2.0F, 5.0F)
                           .withCentre(circle.getCentre().translated(0.0F, -2.0F)));
        }
    }
};

} // namespace evenflow::app
