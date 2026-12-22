// SPDX-License-Identifier: AGPL-3.0-or-later

#include "device_card.hpp"

#include "parts.hpp"

#include <algorithm>
#include <memory>

namespace evenflow::app {

namespace {

constexpr float corner = 4.0F;
constexpr int button_size = 26;

void paint_upwards(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                   const juce::Font& font, juce::Justification justification)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.addTransform(juce::AffineTransform::rotation(-juce::MathConstants<float>::halfPi)
                       .translated(area.getX(), area.getBottom()));
    g.setFont(font);
    g.drawText(text, juce::Rectangle<float>(area.getHeight(), area.getWidth()), justification, true);
}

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

// The round switch: filled, with a mark in it, while the Device is on.
class DeviceCard::Power final : public juce::Button {
public:
    explicit Power(const juce::String& name) : juce::Button(name)
    {
        setTitle(name + " on");
        setClickingTogglesState(false); // the model says when it is
        setToggleable(true);
    }

private:
    void paintButton(juce::Graphics& g, bool over, bool) override
    {
        const auto style =
            look::card(getToggleState() ? look::CardState::on : look::CardState::off).power;
        const auto circle = getLocalBounds().toFloat().withSizeKeepingCentre(14.0F, 14.0F);
        auto shown = style;
        if (over) {
            shown.outline = look::ink;
        }
        parts::paint_shape(g, circle, shown, circle.getHeight() / 2.0F);
        if (style.sign_colour) {
            g.setColour(parts::to_juce(*style.sign_colour));
            g.fillRect(juce::Rectangle<float>(2.0F, 5.0F)
                           .withCentre(circle.getCentre().translated(0.0F, -2.0F)));
        }
    }
};

class DeviceCard::Fold final : public juce::Button {
public:
    explicit Fold(const juce::String& name) : juce::Button(name) {}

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

DeviceCard::DeviceCard(const juce::String& name)
    : name_(name), power_(std::make_unique<Power>(name)), fold_(std::make_unique<Fold>(name))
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

void DeviceCard::show_folded(bool folded)
{
    if (folded != folded_) {
        folded_ = folded;
        fold_->show(name_, folded);
        resized();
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
    const auto style = look::card(state_);
    const auto area = getLocalBounds().toFloat();
    parts::paint_shape(g, area, style.card, corner);
    const juce::String words = style.words;
    if (!folded_) {
        g.setColour(parts::to_juce(look::line));
        g.fillRect(area.withTop(static_cast<float>(head_height - 1)).withHeight(1.0F));
        auto head = getLocalBounds().withHeight(head_height).withTrimmedLeft(button_size + 6)
                        .withTrimmedRight(button_size + 8).toFloat();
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
    paint_upwards(g, name_, {2.0F, 62.0F, 18.0F, area.getHeight() - 70.0F},
                  parts::font(14.0F, parts::Weight::semi_bold), juce::Justification::centredLeft);
    const auto side = juce::Rectangle<float>(21.0F, 62.0F, 16.0F, area.getHeight() - 72.0F);
    const auto note_font = parts::font(look::smallest_text, parts::Weight::semi_bold);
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
    paint_upwards(g, words, side.withTrimmedBottom(4.0F), note_font, juce::Justification::centredLeft);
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
