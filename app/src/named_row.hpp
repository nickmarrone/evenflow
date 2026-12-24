// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>

namespace evenflow::app {

// A row of a card: a name at the left, and a control that fills what is left of it.
class NamedRow final : public juce::Component {
public:
    NamedRow(const juce::String& name, juce::Component& control, int width = 0)
        : name_(name), control_(control), width_(width)
    {
        setInterceptsMouseClicks(false, true);
        addAndMakeVisible(control_);
    }

    // Takes the control, for one that was made part of the card after this.
    void adopt() { addAndMakeVisible(control_); }

    void set_name(const juce::String& name)
    {
        if (name != name_) {
            name_ = name;
            resized();
            repaint();
        }
    }

    // Room at the right end for something else.
    void keep(int room)
    {
        if (room != room_) {
            room_ = room;
            resized();
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(parts::font());
        g.setColour(parts::to_juce(look::muted));
        g.drawText(name_, name_area_, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedRight(room_);
        const int name = juce::roundToInt(parts::width_of(name_, parts::font())) + 6;
        const int most = std::max(0, area.getWidth() - (width_ > 0 ? width_ : 64));
        name_area_ = area.removeFromLeft(std::min(name, most));
        const auto control = width_ > 0 ? area.removeFromRight(width_) : area;
        control_.setBounds(control.withSizeKeepingCentre(control.getWidth(), 26));
    }

private:
    juce::String name_;
    juce::Rectangle<int> name_area_;
    juce::Component& control_;
    int width_;
    int room_ = 0;
};

} // namespace evenflow::app
