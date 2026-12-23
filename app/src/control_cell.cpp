// SPDX-License-Identifier: AGPL-3.0-or-later

#include "control_cell.hpp"

#include "parts.hpp"

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int words_height = 20;
constexpr int slider_height = 14;
constexpr int release_width = 54;
constexpr int release_gap = 6;
constexpr int map_width = 34;
constexpr int least_value_width = 28;

} // namespace

ControlCell::ControlCell(const juce::String& name, ControlSpec spec)
    : name_(name), slider_(std::move(spec))
{
    setTitle(name + " cell");
    slider_.setTitle(name);
    slider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    slider_.setSliderStyle(juce::Slider::LinearHorizontal);
    addAndMakeVisible(slider_);

    value_.setTitle(name + " value");
    value_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    value_.setJustificationType(juce::Justification::centredRight);
    value_.setBorderSize({0, 0, 0, 0});
    value_.setEditable(true);
    value_.onTextChange = [this] {
        slider_.setValue(slider_.getValueFromText(value_.getText()), juce::sendNotificationSync);
        show_value();
    };
    addAndMakeVisible(value_);
    slider_.onValueChange = [this] {
        show_value();
        if (on_change) {
            on_change();
        }
    };

    release_.setTitle("Release " + name);
    release_.setToggleState(true, juce::dontSendNotification);
    release_.onClick = [this] {
        if (on_release) {
            on_release();
        }
    };
    addChildComponent(release_);
    map_.setTitle("Map to " + name);
    map_.setToggleState(true, juce::dontSendNotification);
    map_.onClick = [this] {
        if (on_map) {
            on_map();
        }
    };
    addChildComponent(map_);
    show_value();
}

void ControlCell::show_value()
{
    if (!value_.isBeingEdited()) {
        value_.setText(slider_.getTextFromValue(slider_.getValue()), juce::dontSendNotification);
        resized();
        repaint();
    }
}

void ControlCell::follow(double value)
{
    const double before = slider_.getValue();
    slider_.follow(value);
    if (slider_.getValue() != before) {
        show_value();
    }
}

void ControlCell::keep(int room)
{
    if (room != room_) {
        room_ = room;
        resized();
    }
}

void ControlCell::show(const Moved& moved)
{
    moved_ = moved;
    slider_.set_mark(moved.mark);
    // The hand cannot move what a Range sets, until it is taken over.
    release_.setVisible(held());
    resized();
    repaint();
}

void ControlCell::offer_mapping(std::optional<look::Source> source, const juce::String& tag)
{
    offered_ = source;
    if (source) {
        map_.setButtonText("+ " + tag);
        map_.setColour(juce::TextButton::buttonOnColourId, parts::to_juce(look::source_colour(*source)));
    }
    map_.setVisible(source.has_value());
    value_.setVisible(!source);
    resized();
    repaint();
}

void ControlCell::enablementChanged()
{
    value_.setEnabled(isEnabled());
    repaint();
}

void ControlCell::resized()
{
    auto area = getLocalBounds();
    if (held()) {
        release_.setBounds(area.removeFromRight(release_width).withSizeKeepingCentre(release_width, 24));
        area.removeFromRight(release_gap);
    }
    auto words = area.removeFromTop(words_height);
    map_.setBounds(words.withTrimmedLeft(words.getWidth() - map_width).withTrimmedBottom(1).withTrimmedTop(1));
    const int wanted = juce::roundToInt(parts::width_of(value_.getText(), value_.getFont())) + 2;
    value_.setBounds(words.removeFromRight(
        std::min(std::max(wanted, least_value_width), words.getWidth() * 2 / 3)));
    area.removeFromRight(room_);
    slider_.setBounds(area.withSizeKeepingCentre(area.getWidth(), slider_height));
}

void ControlCell::paint(juce::Graphics& g)
{
    auto words = getLocalBounds().withHeight(words_height).toFloat();
    if (offered_) {
        words.setRight(static_cast<float>(map_.getX() - 4));
    } else {
        words.setRight(static_cast<float>(value_.getX() - 4));
    }
    const auto name_font = parts::font();
    const auto tag_font = parts::font(look::smallest_text, parts::Weight::bold);
    const bool tagged = moved_.tag.isNotEmpty() && !held() && !offered_ && isEnabled();
    const juce::String more = tagged && moved_.more > 0 ? "+" + juce::String(moved_.more) : juce::String();
    const float tag_width = tagged ? parts::width_of(moved_.tag, tag_font) + 5.0F : 0.0F;
    const float more_width = more.isNotEmpty() ? parts::width_of(more, tag_font) + 3.0F : 0.0F;
    const float name_width = std::min(parts::width_of(name_, name_font) + 1.0F,
                                      words.getWidth() - tag_width - more_width);
    g.setFont(name_font);
    g.setColour(parts::to_juce(look::muted));
    g.drawText(name_, words.removeFromLeft(name_width), juce::Justification::centredLeft, true);
    if (tagged) {
        g.setFont(tag_font);
        g.setColour(parts::to_juce(look::source_colour(moved_.mark.source)));
        g.drawText(moved_.tag, words.removeFromLeft(tag_width), juce::Justification::centredRight, false);
        g.setColour(parts::to_juce(look::ink));
        g.drawText(more, words.removeFromLeft(more_width), juce::Justification::centredRight, false);
    }
}

void ControlCell::paintOverChildren(juce::Graphics& g)
{
    if (offered_) {
        parts::paint_shape(g, getLocalBounds().toFloat(), look::can_be_mapped(*offered_));
    }
}

} // namespace evenflow::app
