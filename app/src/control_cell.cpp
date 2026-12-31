// SPDX-License-Identifier: AGPL-3.0-or-later

#include "control_cell.hpp"

#include "parts.hpp"

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int in_a_row_value_width = 42;
constexpr int words_height = 20;
constexpr int slider_height = 14;
constexpr int release_width = 54;
constexpr int release_gap = 6;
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
    // Tab goes to the slider alone, where Return types a value.
    value_.setWantsKeyboardFocus(false);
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
        auto* const guide = SourceGuide::current();
        if (guide != nullptr && destination_) {
            guide->release(*destination_);
        }
    };
    addChildComponent(release_);
    tag_.set_releases(false);
    addChildComponent(tag_);
    map_.setTitle("Map " + name);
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

void ControlCell::set_in_a_row(bool in_a_row)
{
    in_a_row_ = in_a_row;
    resized();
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
    held_ = moved.mark.kind == look::Mark::held;
    tag_.show(moved.mark.source, moved.tag, moved.more);
    slider_.set_mark(moved.mark);
    release_.setVisible(held_);
    resized();
    repaint();
}

void ControlCell::show_sources(const ControlModulation& modulation)
{
    destination_ = modulation.destination;
    map_.set_destination(destination_);
    slider_.set_destination(destination_);
    if (tag_.show(modulation) || held_ != modulation.held) {
        held_ = modulation.held;
        release_.setVisible(held_);
        resized();
        repaint();
    }
}

void ControlCell::set_name(const juce::String& name)
{
    if (name != name_) {
        name_ = name;
        repaint();
    }
}

void ControlCell::offer_mapping(std::optional<look::Source> source, const juce::String& tag)
{
    map_.offer(source ? std::optional(SourceGuide::Waiting{*source, tag.toStdString()})
                      : std::nullopt);
    offered();
}

void ControlCell::offer_mapping(bool can, const std::string& voices)
{
    map_.offer(can, voices);
    offered();
}

// The plus is where the value is.
void ControlCell::offered()
{
    if (value_.isVisible() == map_.isVisible()) {
        value_.setVisible(!map_.isVisible());
        resized();
        repaint();
    }
}

void ControlCell::enablementChanged()
{
    value_.setEnabled(isEnabled());
    repaint();
}

void ControlCell::resized()
{
    auto area = getLocalBounds();
    if (held_) {
        release_.setBounds(area.removeFromRight(release_width).withSizeKeepingCentre(release_width, 24));
        area.removeFromRight(release_gap);
    }
    if (in_a_row_) {
        area.removeFromLeft(juce::roundToInt(parts::width_of(name_, parts::font())) + 6);
        value_.setBounds(area.removeFromRight(in_a_row_value_width));
        slider_.setBounds(area.withSizeKeepingCentre(area.getWidth(), slider_height));
        return;
    }
    auto words = area.removeFromTop(words_height);
    map_.setBounds(getLocalBounds());
    const int whole = words.getWidth();
    const int wanted = juce::roundToInt(parts::width_of(value_.getText(), value_.getFont())) + 2;
    value_.setBounds(words.removeFromRight(
        std::min(std::max(wanted, least_value_width), words.getWidth() * 2 / 3)));
    if (map_.isVisible()) {
        words.setWidth(whole - map_.sign_width() - 2);
    }
    if (tag_.isVisible()) {
        const int tag = tag_.wanted_width();
        const int named = juce::roundToInt(parts::width_of(name_, parts::font())) + 5;
        tag_.setBounds(words.getX() + std::max(0, std::min(named, words.getWidth() - tag)),
                       words.getY(), std::min(tag, words.getWidth()), words.getHeight());
    }
    area.removeFromRight(room_);
    slider_.setBounds(area.withSizeKeepingCentre(area.getWidth(), slider_height));
}

void ControlCell::paint(juce::Graphics& g)
{
    auto words = getLocalBounds().withHeight(in_a_row_ ? getHeight() : words_height);
    words.setRight(in_a_row_          ? slider_.getX()
                   : tag_.isVisible() ? tag_.getX() - 2
                   : map_.isVisible() ? getWidth() - map_.sign_width() - 2
                                      : value_.getX() - 4);
    g.setFont(parts::font());
    g.setColour(parts::to_juce(look::muted));
    g.drawText(name_, words, juce::Justification::centredLeft, true);
}

} // namespace evenflow::app
