// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "parts.hpp"

#include <evenflow/app/grid_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace evenflow::app {

// Back to Timeline (UI-123): a turning arrow and a word. While it waits it is dashed, as what
// waits is everywhere, and says how long it does.
class BackButton final : public juce::Button {
public:
    explicit BackButton(const juce::String& word) : juce::Button(word), word_(word)
    {
        setMouseClickGrabsKeyboardFocus(false);
    }

    // For a track: there only while it can go back.
    void show(const juce::String& track, const GridModel::Side& side, bool large)
    {
        setTitle("Back to Timeline: " + track);
        setTooltip("Brings this track back from the Grid to its Timeline, on the next boundary "
                   "of the launch quantization");
        setVisible(side.can_go_back());
        if (std::exchange(left_, side.back_left) != side.back_left
            || std::exchange(large_, large) != large) {
            repaint();
        }
    }

    [[nodiscard]] static int width_for(const juce::String& word)
    {
        return juce::roundToInt(parts::width_of(word, parts::font())) + 32;
    }

private:
    void paintButton(juce::Graphics& g, bool, bool) override
    {
        const bool waits = left_.has_value();
        const auto area = getLocalBounds().toFloat();
        const auto style = look::button(false);
        parts::paint_shape(g, area,
                           waits ? look::PartStyle{.fill = look::ground, .outline = look::ink,
                                                   .line_width = 2.0F, .dashed = true}
                                 : style);
        const auto font = parts::font(large_ ? 15.0F : look::usual_text,
                                      waits ? parts::Weight::bold : parts::Weight::regular);
        const juce::String said = !waits            ? word_
                                  : left_->empty() ? juce::String("...")
                                                   : juce::String(*left_);
        const float wide = parts::width_of(said, font);
        constexpr float arrow = 10.0F;
        const float gap = std::min(4.0F, std::max(1.0F, area.getWidth() - wide - arrow - 6.0F));
        const float x = area.getCentreX() - (wide + arrow + gap) / 2.0F;
        const float y = area.getCentreY();
        g.setColour(parts::to_juce(look::ink));
        juce::Path turn;
        turn.startNewSubPath(x + 4.0F, y - 5.5F);
        turn.lineTo(x + 0.8F, y - 2.0F);
        turn.lineTo(x + 4.0F, y + 1.5F);
        turn.startNewSubPath(x + 0.8F, y - 2.0F);
        turn.lineTo(x + 6.0F, y - 2.0F);
        turn.addArc(x + 3.0F, y - 2.0F, 6.5F, 6.5F, 0.0F, juce::MathConstants<float>::pi);
        turn.lineTo(x + 2.0F, y + 4.5F);
        g.strokePath(turn, juce::PathStrokeType(1.6F));
        g.setFont(font);
        g.drawText(said,
                   juce::Rectangle<float>(x + arrow + gap, area.getY(), wide + 4.0F,
                                          area.getHeight()),
                   juce::Justification::centredLeft, false);
    }

    juce::String word_;
    std::optional<std::string> left_;
    bool large_ = false;
};

} // namespace evenflow::app
