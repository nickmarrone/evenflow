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

// Record (UI-130, UI-143): its sign alone while it is off, with a word and a dashed outline while
// it waits for the transport or the loop range, or while it is counted in, and with words on red while it records: how many tracks' inputs, or
// that it is what the Grid plays. The button for its menu stands beside it.
class RecordButton final : public juce::Button {
public:
    enum class State : std::uint8_t { off, waits, counts, records };
    static constexpr int without_words = 40;
    static constexpr int with_words = 98;

    explicit RecordButton(const juce::String& name) : juce::Button(name)
    {
        setTooltip(tip());
    }

    // With so many tracks armed, or recorded, bars of the count-in left, and Punch on or off.
    void show(State state, std::size_t tracks, int bars, bool punches)
    {
        if (state != state_ || tracks != tracks_ || bars != bars_ || punches != punches_) {
            state_ = state;
            tracks_ = tracks;
            bars_ = bars;
            punches_ = punches;
            setToggleState(state != State::off, juce::dontSendNotification);
            setTooltip(tip());
            repaint();
        }
    }
    [[nodiscard]] State state() const noexcept { return state_; }

private:
    [[nodiscard]] juce::String tip() const
    {
        const juce::String what = tracks_ > 0 ? "what comes in on the armed tracks"
                                              : "what the Grid plays";
        const juce::String where = punches_ ? " inside the loop range" : "";
        return state_ == State::waits
                   ? juce::String(punches_ ? "Waits for the transport to come into the loop range"
                                           : "Waits for the transport to run")
                         + "; click to switch it off"
               : state_ == State::counts
                   ? "Counted in: " + juce::String(bars_)
                         + (bars_ == 1 ? " bar is" : " bars are") + " left. Stop ends it"
               : state_ == State::records
                   ? "Records " + what + where + "; click to end the recording"
                   : "Records " + what + where + " into the Timeline";
    }
    [[nodiscard]] juce::StringArray words() const
    {
        if (state_ == State::waits) {
            return {"Waiting"};
        }
        if (state_ == State::counts) {
            return {"Count-in", juce::String(bars_)};
        }
        if (tracks_ == 0) {
            return {"Performance"};
        }
        return {"Recording", juce::String(tracks_) + (tracks_ == 1 ? " track" : " tracks")};
    }
    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto area = getLocalBounds().toFloat();
        auto style = look::button(false);
        if (state_ == State::records) {
            style.fill = look::stop_all;
            style.outline = look::ink;
            style.line_width = 1.5F;
        } else if (state_ != State::off) {
            style.fill.reset();
            style.outline = look::ink;
            style.line_width = 1.5F;
            style.dashed = true;
        }
        parts::paint_shape(g, area, style);
        const bool off = state_ == State::off;
        const juce::Point<float> centre =
            off ? area.getCentre() : juce::Point<float>(19.0F, area.getCentreY());
        const auto disc = [&](float size) {
            return juce::Rectangle<float>(size, size).withCentre(centre);
        };
        g.setColour(parts::to_juce(off && (over || down) ? look::live : look::ink));
        if (state_ == State::records) {
            g.fillEllipse(disc(16.0F));
        } else {
            g.drawEllipse(disc(18.0F), 2.0F);
            g.fillEllipse(disc(8.0F));
        }
        if (!off) {
            g.setFont(parts::font(tracks_ == 0 && state_ == State::records ? look::smallest_text
                                                                          : look::usual_text,
                                  parts::Weight::bold));
            g.drawFittedText(words().joinIntoString("\n"),
                             getLocalBounds().withTrimmedLeft(34).withTrimmedRight(2),
                             juce::Justification::centredLeft, 2, 1.0F);
        }
    }

    State state_ = State::off;
    int bars_ = 0;
    bool punches_ = false;
    std::size_t tracks_ = 0;
};

// Opens the menu of Record; light while that is open.
class RecordMenuButton final : public juce::Button {
public:
    static constexpr int width = 24;
    RecordMenuButton() : juce::Button("Record settings")
    {
        getProperties().set("opens", "Record settings");
    }

private:
    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto area = getLocalBounds().toFloat();
        const bool on = getToggleState();
        auto style = look::button(false);
        if (on) {
            style.fill = look::ink;
        }
        parts::paint_shape(g, area, style);
        const auto centre = area.getCentre();
        juce::Path arrow;
        arrow.startNewSubPath(centre.translated(-4.0F, -2.0F));
        arrow.lineTo(centre.translated(0.0F, 2.5F));
        arrow.lineTo(centre.translated(4.0F, -2.0F));
        g.setColour(parts::to_juce(on             ? look::ink_on_light
                                   : over || down ? look::live
                                                  : look::ink));
        g.strokePath(arrow, juce::PathStrokeType(2.0F));
    }
};

// Makes clips of what was played while nothing recorded (UI-145); says how far back that goes.
class KeepButton final : public juce::Button {
public:
    static constexpr int width = 44;
    KeepButton() : juce::Button("Keep what was played") {}
    void show(int minutes)
    {
        if (minutes != minutes_) {
            minutes_ = minutes;
            setTooltip("Makes clips of what came in on the armed tracks in the last "
                       + (minutes == 1 ? juce::String("minute")
                                       : juce::String(minutes) + " minutes")
                       + ", though it was not recorded");
            repaint();
        }
    }

private:
    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto area = getLocalBounds();
        parts::paint_shape(g, area.toFloat(), look::button(false));
        g.setColour(parts::to_juce(over || down ? look::live : look::ink));
        g.setFont(parts::font(look::smallest_text, parts::Weight::bold));
        g.drawFittedText("Keep\n" + juce::String(minutes_) + " min", area,
                         juce::Justification::centred, 2, 1.0F);
    }

    int minutes_ = -1;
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
        const bool roomy = area.getWidth() > 40.0F; // for its name
        g.setColour(parts::to_juce(on ? look::edge : look::nickel));
        g.fillEllipse(jack);
        g.setColour(parts::to_juce(look::well));
        g.fillEllipse(jack.reduced(4.0F));
        g.setColour(parts::to_juce(on ? look::ink_on_light : look::ink));
        if (roomy) {
            g.setFont(parts::font());
            g.drawText(getButtonText(), area.withTrimmedLeft(29.0F),
                       juce::Justification::centredLeft, false);
        }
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
        if (area.getWidth() > 40.0F) { // there is room for its name
            g.setFont(parts::font());
            g.drawText(getButtonText(), area.withTrimmedLeft(28.0F),
                       juce::Justification::centredLeft, false);
        }
    }
};

// Two faders and two pads: controllers are being mapped (UI-158).
class MapControllersButton final : public juce::Button {
public:
    static constexpr int width = 34;
    MapControllersButton() : juce::Button("Map controllers") {}

private:
    void paintButton(juce::Graphics& g, bool, bool) override
    {
        const bool on = getToggleState();
        paint_switch(g, getLocalBounds().toFloat(), on);
        g.setColour(parts::to_juce(on ? look::ink_on_light : look::ink));
        const float y = static_cast<float>(getHeight()) / 2.0F - 8.0F;
        g.fillRect(9.0F, y, 2.0F, 17.0F);
        g.fillRect(16.0F, y, 2.0F, 17.0F);
        g.fillRoundedRectangle(7.0F, y + 3.0F, 6.0F, 4.0F, 1.0F);
        g.fillRoundedRectangle(14.0F, y + 9.0F, 6.0F, 4.0F, 1.0F);
        g.drawRoundedRectangle(22.8F, y + 1.8F, 5.0F, 5.0F, 1.0F, 1.6F);
        g.fillRoundedRectangle(22.0F, y + 10.0F, 6.0F, 6.0F, 1.0F);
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
