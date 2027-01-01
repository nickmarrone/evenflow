// SPDX-License-Identifier: AGPL-3.0-or-later

#include "frozen_parts.hpp"

#include "keyboard_focus.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <cmath>
#include <numbers>

namespace evenflow::app {

void parts::paint_frozen_sign(juce::Graphics& g, juce::Point<float> centre, float size)
{
    juce::Path sign;
    for (int n = 0; n < 3; ++n) {
        const float turned = static_cast<float>(n) * std::numbers::pi_v<float> / 3.0F;
        const juce::Point<float> to(std::sin(turned) * size / 2.0F, std::cos(turned) * size / 2.0F);
        sign.startNewSubPath(centre - to);
        sign.lineTo(centre + to);
    }
    g.strokePath(sign, juce::PathStrokeType(std::max(1.6F, size / 8.0F)));
}

// ---- In a row -------------------------------------------------------------------------------

FrozenBadge::FrozenBadge()
{
    setInterceptsMouseClicks(false, false);
}

bool FrozenBadge::show(const juce::String& track, FreezeModel::State state,
                       const std::string& words)
{
    const juce::String now = utf8(words);
    if (now == words_ && state == state_) {
        return false;
    }
    const int before = wanted_width();
    state_ = state;
    words_ = now;
    setTitle(words_.isEmpty() ? juce::String() : track + ": " + words_);
    repaint();
    return wanted_width() != before;
}

int FrozenBadge::wanted_width() const
{
    return words_.isEmpty()
               ? 0
               : static_cast<int>(std::ceil(parts::width_of(
                     words_, parts::font(look::smallest_text, parts::Weight::semi_bold))))
                     + 25;
}

void FrozenBadge::paint(juce::Graphics& g)
{
    using State = FreezeModel::State;
    const auto area = getLocalBounds().toFloat().reduced(0.75F);
    const bool solid = state_ == State::frozen;
    const auto ink = parts::to_juce(solid                      ? look::ink_on_light
                                    : state_ == State::missing ? look::warning
                                                               : look::ink);
    g.setColour(parts::to_juce(solid ? look::ink : look::ground));
    g.fillRoundedRectangle(area, 3.0F);
    g.setColour(ink);
    if (!solid) {
        juce::Path edge;
        edge.addRoundedRectangle(area, 3.0F);
        const juce::PathStrokeType line(1.5F);
        if (state_ == State::freezing || state_ == State::waits) {
            const float dashes[] = {4.0F, 3.0F};
            juce::Path dashed;
            line.createDashedStroke(dashed, edge, dashes, 2);
            g.fillPath(dashed);
        } else {
            g.strokePath(edge, line);
        }
    }
    const auto middle = static_cast<float>(getHeight()) / 2.0F;
    if (state_ == State::missing) {
        parts::paint_warning(g, {5.0F, middle - 5.0F, 10.0F, 10.0F}, look::warning);
    } else {
        parts::paint_frozen_sign(g, {10.0F, middle}, 10.0F);
    }
    g.setColour(ink);
    g.setFont(parts::font(look::smallest_text, parts::Weight::semi_bold));
    g.drawText(words_, getLocalBounds().withTrimmedLeft(19), juce::Justification::centredLeft, false);
}

// ---- In a strip -----------------------------------------------------------------------------

FrozenWord::FrozenWord()
{
    setInterceptsMouseClicks(false, false);
}

void FrozenWord::show(const juce::String& track, FreezeModel::State state)
{
    using State = FreezeModel::State;
    const juce::String word = state == State::not_frozen ? ""
                              : state == State::waits || state == State::freezing ? "Freezing"
                                                                                   : "Frozen";
    setVisible(word.isNotEmpty());
    if (word != word_) {
        word_ = word;
        setTitle(word.isEmpty() ? juce::String() : track + ": " + word);
        repaint();
    }
}

void FrozenWord::paint(juce::Graphics& g)
{
    const juce::Graphics::ScopedSaveState keep(g);
    g.addTransform(juce::AffineTransform::rotation(-juce::MathConstants<float>::halfPi)
                       .translated(0.0F, static_cast<float>(getHeight())));
    g.setColour(parts::to_juce(look::ink));
    g.setFont(parts::font(look::smallest_text, parts::Weight::semi_bold));
    g.drawText(word_, 0, 0, getHeight(), getWidth(), juce::Justification::centredLeft, false);
}

// ---- Before the Devices ---------------------------------------------------------------------

FrozenCard::FrozenCard()
{
    setTitle("Frozen");
    heading_.setFont(parts::font(20.0F, parts::Weight::bold));
    text_.setText("Its sound plays in place of its Devices.\nClips can still be launched and "
                  "moved.\nVolume, pan and Sends work as before.",
                  juce::dontSendNotification);
    text_.setJustificationType(juce::Justification::topLeft);
    remark_.setTitle("About the frozen sound");
    remark_.setJustificationType(juce::Justification::centredLeft);
    for (juce::Label* const label : {&heading_, &text_, &remark_}) {
        label->setMinimumHorizontalScale(1.0F);
        addAndMakeVisible(*label);
    }
    for (juce::Label* const label : {&heading_, &text_}) {
        label->setColour(juce::Label::textColourId, parts::to_juce(look::ink_on_light));
    }
    unfreeze_.setTooltip("Plays the track through its Devices again, which can then be changed");
    unfreeze_.onClick = [this] {
        if (on_unfreeze) {
            on_unfreeze();
        }
    };
    again_.setTooltip("Renders the track anew, at the tempo as it is now");
    again_.onClick = [this] {
        if (on_freeze_again) {
            on_freeze_again();
        }
    };
    for (juce::TextButton* const button : {&unfreeze_, &again_}) {
        button->setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(*button);
    }
}

void FrozenCard::show(FreezeModel::State state, const std::string& words, const std::string& remark)
{
    using State = FreezeModel::State;
    heading_.setText(state == State::frozen || state == State::stretched ? juce::String("Frozen")
                                                                         : utf8(words),
                     juce::dontSendNotification);
    remark_.setText(utf8(remark), juce::dontSendNotification);
    remark_.setVisible(!remark.empty());
    // It is rendered already.
    again_.setEnabled(state != State::waits && state != State::freezing);
    repaint();
}

void FrozenCard::paint(juce::Graphics& g)
{
    g.setColour(parts::to_juce(look::ink));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 4.0F);
    g.setColour(parts::to_juce(look::ink_on_light));
    parts::paint_frozen_sign(g, {26.0F, 26.0F}, 20.0F);
    if (remark_.isVisible()) {
        g.setColour(parts::to_juce(look::ground));
        const auto box = remark_.getBounds().withLeft(12).toFloat();
        g.fillRoundedRectangle(box, 3.0F);
        parts::paint_warning(g, {box.getX() + 8.0F, box.getCentreY() - 6.0F, 12.0F, 12.0F},
                             look::warning);
    }
}

void FrozenCard::resized()
{
    auto area = getLocalBounds().reduced(12, 10);
    heading_.setBounds(area.removeFromTop(32).withTrimmedLeft(28));
    auto buttons = area.removeFromBottom(28);
    unfreeze_.setBounds(buttons.removeFromLeft((buttons.getWidth() - 8) / 2));
    buttons.removeFromLeft(8);
    again_.setBounds(buttons);
    area.removeFromBottom(8);
    remark_.setBounds(area.removeFromBottom(std::min(44, area.getHeight() / 2)).withTrimmedLeft(26));
    area.removeFromBottom(4);
    text_.setBounds(area);
}

} // namespace evenflow::app
