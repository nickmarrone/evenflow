// SPDX-License-Identifier: AGPL-3.0-or-later

#include "device_card.hpp"

#include "fold_button.hpp"
#include "parts.hpp"
#include "power_button.hpp"

#include <algorithm>
#include <memory>

namespace evenflow::app {

namespace {

constexpr float corner = 4.0F;
constexpr int button_size = 26;

// What a screen reader hears of a card: its state in words.
class StateText final : public juce::AccessibilityTextValueInterface {
public:
    explicit StateText(const DeviceCard& card) : card_(card) {}
    [[nodiscard]] bool isReadOnly() const override { return true; }
    [[nodiscard]] juce::String getCurrentValueAsString() const override
    {
        const juce::String words = look::card(card_.state()).words;
        return words.isEmpty() ? juce::String("On") : words;
    }
    void setValueAsString(const juce::String&) override {}

private:
    const DeviceCard& card_;
};

} // namespace

DeviceCard::DeviceCard(const juce::String& name)
    : name_(name), power_(std::make_unique<PowerButton>(name)), fold_(std::make_unique<FoldButton>(name))
{
    setTitle(name);
    power_->setToggleState(true, juce::dontSendNotification);
    power_->onClick = [this] {
        if (on_switch) {
            on_switch();
        }
    };
    fold_->show(name_, folded_);
    fold_->onClick = [this] {
        if (on_fold) {
            on_fold();
        }
    };
    addAndMakeVisible(*power_);
    addAndMakeVisible(*fold_);
}

DeviceCard::~DeviceCard() = default;

void DeviceCard::show_state(look::CardState state)
{
    if (state != state_) {
        state_ = state;
        power_->setToggleState(state != look::CardState::off, juce::dontSendNotification);
        repaint();
    }
}

void DeviceCard::show_name(const juce::String& name)
{
    if (name != name_) {
        name_ = name;
        power_->setTitle("Power"); // in a group that is named after the Device
        fold_->show(name_, folded_);
        repaint();
    }
}

void DeviceCard::show_enabled(bool enabled)
{
    power_->setToggleState(enabled, juce::dontSendNotification);
}

void DeviceCard::keep_head(int width)
{
    if (width != head_room_) {
        head_room_ = width;
        repaint();
    }
}

void DeviceCard::show_folded(bool folded)
{
    if (folded != folded_) {
        folded_ = folded;
        fold_->show(name_, folded);
        resized();
        repaint();
    }
}

void DeviceCard::show_switch(bool shown)
{
    power_->setVisible(shown);
    repaint();
}

void DeviceCard::show_warning(const juce::String& words)
{
    if (words != warning_) {
        warning_ = words;
        repaint();
    }
}

void DeviceCard::show_selected(bool selected)
{
    if (selected != selected_) {
        selected_ = selected;
        repaint();
    }
}

void DeviceCard::show_level(const MeterModel::View& level)
{
    level_ = level;
    if (folded_) {
        repaint();
    }
}

void DeviceCard::show_notes(bool notes)
{
    if (notes_ != notes) {
        notes_ = notes;
        if (folded_) {
            repaint();
        }
    }
}

juce::Rectangle<int> DeviceCard::content_area() const
{
    return folded_ ? juce::Rectangle<int>() : getLocalBounds().withTrimmedTop(head_height);
}

std::unique_ptr<juce::AccessibilityHandler> DeviceCard::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::group, juce::AccessibilityActions{},
        juce::AccessibilityHandler::Interfaces{std::make_unique<StateText>(*this)});
}

void DeviceCard::resized()
{
    if (folded_) {
        fold_->setBounds((getWidth() - button_size) / 2, 3, button_size, button_size);
        power_->setBounds((getWidth() - button_size) / 2, 32, button_size, button_size);
    } else {
        power_->setBounds(4, 3, button_size, button_size);
        fold_->setBounds(getWidth() - button_size - 4, 3, button_size, button_size);
    }
}

void DeviceCard::paint(juce::Graphics& g)
{
    auto style = look::card(state_);
    if (warning_.isNotEmpty()) {
        style.note = look::card(look::CardState::crashed).note;
    }
    const auto area = getLocalBounds().toFloat();
    parts::paint_shape(g, area, style.card, corner);
    const juce::String words = warning_.isNotEmpty() ? warning_ : juce::String(style.words);
    if (!folded_) {
        g.setColour(parts::to_juce(look::line));
        g.fillRect(area.withTop(static_cast<float>(head_height - 1)).withHeight(1.0F));
        auto head = getLocalBounds().withHeight(head_height).withTrimmedLeft(power_->isVisible() ? button_size + 6 : 12)
                        .withTrimmedRight(button_size + 8 + head_room_).toFloat();
        const auto name_font = parts::font(15.0F, parts::Weight::semi_bold);
        g.setFont(name_font);
        g.setColour(parts::to_juce(style.name));
        g.drawText(name_, head.removeFromLeft(std::min(head.getWidth(), parts::width_of(name_, name_font) + 8.0F)),
                   juce::Justification::centredLeft, true);
        if (style.note) {
            const auto note_font = parts::font(look::smallest_text, parts::Weight::semi_bold);
            const bool warns = style.note->sign == look::Sign::triangle;
            const float wide = parts::width_of(words, note_font) + (warns ? 26.0F : 12.0F);
            auto note = head.removeFromLeft(std::min(head.getWidth(), wide));
            note = note.withSizeKeepingCentre(note.getWidth(), 18.0F);
            parts::paint_shape(g, note, *style.note, 2.0F);
            note.reduce(6.0F, 0.0F);
            if (warns) {
                parts::paint_warning(g, note.removeFromLeft(10.0F).withSizeKeepingCentre(9.0F, 9.0F),
                                     *style.note->sign_colour);
                note.removeFromLeft(4.0F);
            }
            g.setFont(note_font);
            g.setColour(parts::to_juce(style.note->text.value_or(look::ink)));
            g.drawText(words, note, juce::Justification::centredLeft, false);
        }
        return;
    }
    g.setColour(parts::to_juce(style.name));
    parts::paint_upwards(g, name_, {2.0F, 62.0F, 18.0F, area.getHeight() - 70.0F},
                  parts::font(14.0F, parts::Weight::semi_bold), juce::Justification::centredLeft);
    const auto side = juce::Rectangle<float>(21.0F, 62.0F, 16.0F, area.getHeight() - 72.0F);
    const auto note_font = parts::font(look::smallest_text, parts::Weight::semi_bold);
    if (!style.note && notes_) {
        const auto light = area.withTop(62.0F).withHeight(10.0F).withSizeKeepingCentre(10.0F, 10.0F);
        g.setColour(parts::to_juce(*notes_ ? look::meter : look::muted));
        if (*notes_) {
            g.fillEllipse(light);
        } else {
            g.drawEllipse(light.reduced(1.0F), 1.5F);
        }
        return;
    }
    if (!style.note) {
        parts::paint_meter(g, side.reduced(2.0F, 0.0F), level_, true);
        return;
    }
    parts::paint_shape(g, side, *style.note, 2.0F);
    g.setColour(parts::to_juce(style.note->text.value_or(look::ink)));
    if (state_ == look::CardState::off) {
        g.setFont(note_font);
        g.drawText(words, area.withTop(58.0F).withHeight(18.0F), juce::Justification::centred, false);
        return;
    }
    parts::paint_upwards(g, words, side.withTrimmedBottom(4.0F), note_font, juce::Justification::centredLeft);
    if (style.note->sign == look::Sign::triangle) {
        parts::paint_warning(g, side.withHeight(16.0F).withSizeKeepingCentre(8.0F, 8.0F),
                             *style.note->sign_colour);
    }
}

void DeviceCard::paintOverChildren(juce::Graphics& g)
{
    if (selected_) {
        parts::paint_shape(g, getLocalBounds().toFloat(), look::selection, corner);
    }
}

} // namespace evenflow::app
