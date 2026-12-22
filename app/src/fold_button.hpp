// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "parts.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// Folds and opens a Device's card or the left panel: two arrows that point to where it
// goes.
class FoldButton final : public juce::Button {
public:
    explicit FoldButton(const juce::String& name) : juce::Button(name) {}

    void show(const juce::String& name, bool folded)
    {
        setTitle((folded ? "Open " : "Fold ") + name);
        folded_ = folded;
        repaint();
    }

private:
    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        parts::paint_shape(g, getLocalBounds().toFloat(), look::button(false));
        const auto centre = getLocalBounds().toFloat().getCentre();
        const float out = folded_ ? 2.5F : -2.5F;
        juce::Path arrows;
        for (const float x : {-3.0F, 3.0F}) {
            arrows.startNewSubPath(centre.translated(x - out, -5.0F));
            arrows.lineTo(centre.translated(x + out, 0.0F));
            arrows.lineTo(centre.translated(x - out, 5.0F));
        }
        g.setColour(parts::to_juce(over || down ? look::live : look::ink));
        g.strokePath(arrows, juce::PathStrokeType(1.8F));
    }

    bool folded_ = false;
};

} // namespace evenflow::app
