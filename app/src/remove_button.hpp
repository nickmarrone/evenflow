// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "keyboard_focus.hpp"
#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// A cross that removes what it stands beside. Its view gives it a title that says what.
class RemoveButton final : public juce::Button {
public:
    RemoveButton() : juce::Button({}) { keep_focus_away(*this); }

private:
    void paintButton(juce::Graphics& g, bool over, bool) override
    {
        const auto cross = getLocalBounds().toFloat().withSizeKeepingCentre(10.0F, 10.0F);
        juce::Path path;
        path.startNewSubPath(cross.getTopLeft());
        path.lineTo(cross.getBottomRight());
        path.startNewSubPath(cross.getTopRight());
        path.lineTo(cross.getBottomLeft());
        g.setColour(parts::to_juce(over ? look::live : look::ink));
        g.strokePath(path, juce::PathStrokeType(1.8F));
    }
};

} // namespace evenflow::app
