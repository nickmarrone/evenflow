// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "parts.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// Play and Stop, with their signs (UI-56). Play is lit while the transport plays.
class PlayButton final : public juce::Button {
public:
    explicit PlayButton(const juce::String& name) : juce::Button(name) {}

private:
    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const bool on = getToggleState();
        const auto area = getLocalBounds().toFloat();
        auto style = look::button(false);
        if (on) {
            style.fill = look::live;
            style.outline.reset();
        }
        parts::paint_shape(g, area, style);
        juce::Path sign;
        const auto centre = area.getCentre();
        sign.addTriangle(centre.translated(-6.5F, -8.5F), centre.translated(-6.5F, 8.5F),
                         centre.translated(8.5F, 0.0F));
        g.setColour(parts::to_juce(on             ? look::ink_on_light
                                   : over || down ? look::live
                                                  : look::ink));
        g.fillPath(sign);
    }
};

// Record (UI-130): its sign alone while it is off, with a word and a dashed outline while it waits
// for the transport, and with a word on red while it records. The word is beside the sign, or
// under it where the button is narrow.
class RecordButton final : public juce::Button {
public:
    enum class State : std::uint8_t { off, waits, records };
    static constexpr int narrow = 50;
    static constexpr int wide = 104; // with a word beside the sign

    explicit RecordButton(const juce::String& name) : juce::Button(name)
    {
        setTooltip(tip(state_));
    }

    void show(State state)
    {
        if (state != state_) {
            state_ = state;
            setToggleState(state != State::off, juce::dontSendNotification);
            setTooltip(tip(state));
            repaint();
        }
    }
    [[nodiscard]] State state() const noexcept { return state_; }

private:
    [[nodiscard]] static const char* tip(State state)
    {
        return state == State::waits     ? "Waits for the transport to run; click to switch it off"
               : state == State::records ? "Records what the Grid plays; click to end the recording"
                                         : "Records what the Grid plays into the Timeline";
    }
    [[nodiscard]] juce::String word() const
    {
        return state_ == State::waits ? "Waiting" : state_ == State::records ? "Records" : "";
    }
    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto area = getLocalBounds().toFloat();
        auto style = look::button(false);
        if (state_ == State::records) {
            style.fill = look::stop_all;
            style.outline = look::ink;
            style.line_width = 1.5F;
        } else if (state_ == State::waits) {
            style.fill.reset();
            style.outline = look::ink;
            style.line_width = 1.5F;
            style.dashed = true;
        }
        parts::paint_shape(g, area, style);
        const juce::String words = word();
        const bool beside = getWidth() > narrow;
        const float size = words.isEmpty() || beside ? 18.0F : 14.0F;
        const juce::Point<float> centre =
            words.isEmpty() ? area.getCentre()
            : beside        ? juce::Point<float>(20.0F, area.getCentreY())
                            : juce::Point<float>(area.getCentreX(), 11.0F);
        g.setColour(parts::to_juce(state_ == State::off && (over || down) ? look::live : look::ink));
        g.drawEllipse(juce::Rectangle<float>(size, size).withCentre(centre), 2.0F);
        g.fillEllipse(juce::Rectangle<float>(size * 0.45F, size * 0.45F).withCentre(centre));
        g.setFont(parts::font(beside ? look::usual_text : look::smallest_text, parts::Weight::bold));
        if (beside) {
            g.drawText(words, getLocalBounds().withTrimmedLeft(36), juce::Justification::centredLeft,
                       false);
        } else {
            g.drawText(words, getLocalBounds().withTrimmedTop(19), juce::Justification::centred,
                       false);
        }
    }

    State state_ = State::off;
};

class StopButton final : public juce::Button {
public:
    explicit StopButton(const juce::String& name) : juce::Button(name) {}

private:
    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto area = getLocalBounds().toFloat();
        parts::paint_shape(g, area, look::button(false));
        g.setColour(parts::to_juce(over || down ? look::live : look::ink));
        g.fillRect(area.withSizeKeepingCentre(13.0F, 13.0F));
    }
};

// Red with round ends and words, so that nobody takes it for Stop.
class StopAllSoundButton final : public juce::Button {
public:
    explicit StopAllSoundButton(const juce::String& name) : juce::Button(name) {}

private:
    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto area = getLocalBounds().toFloat();
        const look::PartStyle style{.fill = look::stop_all,
                                    .outline = look::ink,
                                    .line_width = over || down ? 3.0F : 1.5F};
        parts::paint_shape(g, area, style, area.getHeight() / 2.0F);

        // A loudspeaker, crossed out.
        const float y = area.getCentreY();
        juce::Path speaker;
        speaker.startNewSubPath(13.0F, y - 3.0F);
        speaker.lineTo(17.0F, y - 3.0F);
        speaker.lineTo(21.0F, y - 7.0F);
        speaker.lineTo(21.0F, y + 7.0F);
        speaker.lineTo(17.0F, y + 3.0F);
        speaker.lineTo(13.0F, y + 3.0F);
        speaker.closeSubPath();
        g.setColour(parts::to_juce(look::ink));
        g.fillPath(speaker);
        g.drawLine(25.0F, y - 3.5F, 32.0F, y + 3.5F, 2.0F);
        g.drawLine(32.0F, y - 3.5F, 25.0F, y + 3.5F, 2.0F);
        g.setFont(parts::font(look::usual_text, parts::Weight::bold));
        g.drawFittedText("Stop all\nsound", getLocalBounds().withTrimmedLeft(38).withTrimmedRight(6),
                         juce::Justification::centredLeft, 2, 1.0F);
    }
};

// What is under the sign and the name of one that stays on.
inline void paint_switch(juce::Graphics& g, juce::Rectangle<float> area, bool on)
{
    g.setColour(parts::to_juce(on ? look::ink : look::field));
    g.fillRoundedRectangle(area, 3.0F);
    if (!on) {
        g.setColour(parts::to_juce(look::edge));
        g.drawRoundedRectangle(area.reduced(0.5F), 3.0F, 1.0F);
    }
}

// A jack and its name (UI-94).
class PatchViewButton final : public juce::Button {
public:
    PatchViewButton() : juce::Button("Patch view") { setClickingTogglesState(true); }

private:
    void paintButton(juce::Graphics& g, bool, bool) override
    {
        const bool on = getToggleState();
        const auto area = getLocalBounds().toFloat();
        paint_switch(g, area, on);
        const auto jack = juce::Rectangle<float>(16.0F, 16.0F).withCentre({16.0F, area.getCentreY()});
        g.setColour(parts::to_juce(on ? look::edge : look::nickel));
        g.fillEllipse(jack);
        g.setColour(parts::to_juce(look::well));
        g.fillEllipse(jack.reduced(4.0F));
        g.setColour(parts::to_juce(on ? look::ink_on_light : look::ink));
        g.setFont(parts::font());
        g.drawText(getButtonText(), area.withTrimmedLeft(29.0F), juce::Justification::centredLeft,
                   false);
    }
};

// A padlock, open or closed, and its name (UI-110).
class LockButton final : public juce::Button {
public:
    LockButton() : juce::Button("Lock") { setClickingTogglesState(true); }

private:
    void paintButton(juce::Graphics& g, bool, bool) override
    {
        const bool on = getToggleState();
        const auto area = getLocalBounds().toFloat();
        paint_switch(g, area, on);
        g.setColour(parts::to_juce(on ? look::ink_on_light : look::ink));
        const float y = area.getCentreY();
        g.fillRoundedRectangle(9.0F, y - 1.0F, 14.0F, 10.0F, 1.0F);
        juce::Path shackle;
        shackle.startNewSubPath(12.0F, y);
        shackle.lineTo(12.0F, y - 4.0F);
        shackle.addCentredArc(16.0F, y - 4.0F, 4.0F, 4.0F, 0.0F,
                              -juce::MathConstants<float>::halfPi,
                              on ? juce::MathConstants<float>::halfPi : 1.0F);
        if (on) {
            shackle.lineTo(20.0F, y);
        }
        g.strokePath(shackle, juce::PathStrokeType(2.0F));
        g.setFont(parts::font());
        g.drawText(getButtonText(), area.withTrimmedLeft(28.0F), juce::Justification::centredLeft,
                   false);
    }
};

// Says On or Off, so that its colour is not all that tells (UI-61).
class OnOffButton final : public juce::TextButton {
public:
    explicit OnOffButton(const juce::String& title)
    {
        setTitle(title);
        setClickingTogglesState(true);
        buttonStateChanged();
    }

    void show(bool on)
    {
        setToggleState(on, juce::dontSendNotification);
        buttonStateChanged();
    }

private:
    void buttonStateChanged() override { setButtonText(getToggleState() ? "On" : "Off"); }
};

} // namespace evenflow::app
