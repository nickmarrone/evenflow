// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>

namespace evenflow::app {

// Beside the mouse, what is dragged from the browser, and under it why it cannot go there
// (BRW-6). In the window's coordinates.
class DragSign final : public juce::Component {
public:
    DragSign()
    {
        setTitle("Dragged from the browser");
        setInterceptsMouseClicks(false, false);
    }

    void show(const juce::String& name, const juce::String& refused, juce::Point<int> mouse)
    {
        name_ = name;
        refused_ = refused;
        setDescription(refused);
        const float text = std::max(parts::width_of(name, name_font()),
                                    parts::width_of(refused, parts::font()));
        const int width = static_cast<int>(text) + 20;
        const int height = refused.isEmpty() ? 26 : 46;
        const auto* const over = getParentComponent();
        const auto room = over != nullptr ? over->getLocalBounds() : juce::Rectangle<int>();
        setBounds(juce::Rectangle<int>(mouse.x + 14, mouse.y + 12, width, height)
                      .constrainedWithin(room));
        setVisible(true);
        repaint();
    }

private:
    static juce::Font name_font() { return parts::font(look::usual_text, parts::Weight::semi_bold); }
    void paint(juce::Graphics& g) override
    {
        parts::paint_shape(g, getLocalBounds().toFloat(),
                           {.fill = look::panel,
                            .outline = refused_.isEmpty() ? look::ink : look::warning,
                            .line_width = 1.5F});
        auto area = getLocalBounds().reduced(10, 4);
        g.setColour(parts::to_juce(look::ink));
        g.setFont(name_font());
        g.drawText(name_, area.removeFromTop(18), juce::Justification::centredLeft, true);
        g.setFont(parts::font());
        g.setColour(parts::to_juce(look::warning));
        g.drawText(refused_, area, juce::Justification::centredLeft, true);
    }

    juce::String name_;
    juce::String refused_;
};

} // namespace evenflow::app
