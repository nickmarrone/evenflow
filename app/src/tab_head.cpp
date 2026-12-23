// SPDX-License-Identifier: AGPL-3.0-or-later

#include "tab_head.hpp"

#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {
constexpr float name_size = 17.0F;
constexpr int bar_width = 5;

juce::Font name_font()
{
    return parts::font(name_size, parts::Weight::semi_bold);
}
} // namespace

TabHead::TabHead(const juce::String& title, juce::String name_part, juce::String kind_part)
    : name_part_(std::move(name_part)), kind_part_(std::move(kind_part))
{
    setInterceptsMouseClicks(false, true);
    setTitle(title);
}

void TabHead::show(const juce::String& name, const juce::String& kind,
                   std::optional<engine::Colour> colour)
{
    if (name != name_ || kind != kind_ || colour != colour_) {
        name_ = name;
        kind_ = kind;
        colour_ = colour;
        repaint();
    }
}

void TabHead::paint(juce::Graphics& g)
{
    if (colour_) {
        g.setColour(parts::to_juce(*colour_));
        g.fillRect(getLocalBounds().removeFromLeft(bar_width).reduced(0, 4));
    }
    g.setFont(name_font());
    g.setColour(parts::to_juce(look::ink));
    g.drawText(name_, name_area(), juce::Justification::centredLeft, true);
    g.setFont(parts::font(look::smallest_text));
    g.setColour(parts::to_juce(look::muted));
    g.drawText(kind_, kind_area(), juce::Justification::centredLeft, true);
}

std::vector<PaintedPart> TabHead::painted_parts() const
{
    if (name_.isEmpty()) {
        return {};
    }
    return {{.role = "text", .name = name_part_, .value = name_, .bounds = name_area()},
            {.role = "text", .name = kind_part_, .value = kind_, .bounds = kind_area()}};
}

juce::Rectangle<int> TabHead::name_area() const
{
    const auto area = getLocalBounds().withTrimmedLeft(colour_ ? bar_width + 6 : 0);
    const int width = juce::roundToInt(parts::width_of(name_, name_font())) + 8;
    return area.withWidth(std::min(width, kind_.isEmpty() ? area.getWidth() : area.getWidth() * 2 / 3));
}

juce::Rectangle<int> TabHead::kind_area() const
{
    return getLocalBounds().withLeft(name_area().getRight());
}

} // namespace evenflow::app
