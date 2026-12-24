// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"
#include "parts.hpp"

#include <evenflow/app/input_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <functional>
#include <vector>

namespace evenflow::app {

// Arm (UI-140): a ring that is empty, has a dot on light while the track is armed, and is a disc
// on red while it is recorded. Without an input it has a dash, and a triangle if that is missing.
class ArmButton final : public juce::Button {
public:
    ArmButton() : juce::Button("Arm") { setMouseClickGrabsKeyboardFocus(false); }

    void show(InputModel::Arm arm)
    {
        if (arm != arm_ || getTooltip().isEmpty()) {
            arm_ = arm;
            setToggleState(arm == Arm::armed || arm == Arm::records, juce::dontSendNotification);
            setTooltip(tip());
            repaint();
        }
    }

private:
    using Arm = InputModel::Arm;

    [[nodiscard]] juce::String tip() const
    {
        switch (arm_) {
        case Arm::none: break;
        case Arm::no_input: return "Has no input to record: choose one in the Input row";
        case Arm::missing: return "The audio device does not have this track's input now";
        case Arm::off:
            return "Arms this track, so that Record takes what comes in on it. Ctrl-click (Cmd on "
                   "a Mac) arms only this one";
        case Arm::armed: return "Armed: Record takes what comes in. Click to disarm";
        case Arm::records: return "Records what comes in. Click to end that on this track";
        }
        return {};
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto all = getLocalBounds().toFloat();
        const float wide = std::min(all.getWidth(), all.getHeight());
        const auto disc = juce::Rectangle<float>(wide, wide).withCentre(all.getCentre()).reduced(1.0F);
        const auto inner = [&](float share) {
            return juce::Rectangle<float>(wide * share, wide * share).withCentre(disc.getCentre());
        };
        const auto fill = [&](engine::Colour colour, juce::Rectangle<float> area) {
            g.setColour(parts::to_juce(colour));
            g.fillEllipse(area);
        };
        const auto ring = [&](engine::Colour colour, juce::Rectangle<float> area, float line) {
            g.setColour(parts::to_juce(colour));
            g.drawEllipse(area, line);
        };
        const engine::Colour light = over || down ? look::live : look::ink;
        switch (arm_) {
        case Arm::none: break;
        case Arm::no_input: {
            juce::Path outline;
            outline.addEllipse(disc);
            juce::Path dashed;
            const float lengths[]{3.0F, 3.0F};
            juce::PathStrokeType(1.0F).createDashedStroke(dashed, outline, lengths, 2);
            g.setColour(parts::to_juce(look::edge));
            g.fillPath(dashed);
            g.setColour(parts::to_juce(look::muted));
            g.fillRect(inner(0.42F).withSizeKeepingCentre(wide * 0.42F, 2.0F));
            break;
        }
        case Arm::missing:
            ring(look::warning, disc, 1.0F);
            parts::paint_warning(g, inner(0.5F).translated(0.0F, -wide * 0.03F), look::warning);
            break;
        case Arm::off:
            fill(look::field, disc);
            ring(look::edge, disc, 1.0F);
            ring(light, inner(0.42F), 2.0F);
            break;
        case Arm::armed:
            fill(light, disc);
            ring(look::ink_on_light, inner(0.46F), 2.0F);
            fill(look::ink_on_light, inner(0.2F));
            break;
        case Arm::records:
            fill(look::stop_all, disc);
            ring(look::ink, disc, 2.0F);
            fill(look::ink, inner(0.5F));
            break;
        }
    }

    Arm arm_ = Arm::none;
};

// What comes in, beside the track's own meter (UI-141): one or two thin bars for sound, whose top
// is lit once the interface has cut peaks off, and one light bar for notes.
class InputLevel final : public juce::Component,
                         public juce::SettableTooltipClient,
                         public PaintsParts {
public:
    static constexpr int width = 10;

    std::function<void()> on_clear_clip;

    // Whether it came or went.
    bool show(const InputModel::View& view)
    {
        const bool changed = view.shown != isVisible();
        setVisible(view.shown);
        view_ = view;
        setTooltip(view.notes           ? "The notes that come in"
                   : view.level.clipped ? "What comes in was cut off at its peaks. Turn it down at "
                                          "the interface. Click to clear"
                                        : "The level of what comes in");
        const Bars now{part(view.level.left), part(view.level.right),
                       juce::roundToInt(view.note_level * 100.0), view.level.clipped};
        if (std::exchange(bars_, now) != now) {
            repaint();
        }
        return changed;
    }

    void paint(juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat();
        const auto bar = [&](juce::Rectangle<float> all, double level, engine::Colour colour) {
            g.setColour(parts::to_juce(look::well));
            g.fillRect(all);
            g.setColour(parts::to_juce(colour));
            g.fillRect(all.removeFromBottom(all.getHeight() * static_cast<float>(level)));
        };
        if (view_.notes) {
            bar(area, view_.note_level, look::ink);
            return;
        }
        const auto of = [](const MeterModel::Channel& side) {
            return MeterModel::fraction(side.peak_db);
        };
        const auto top = area.withHeight(4.0F);
        if (view_.stereo) {
            const auto left = area.removeFromLeft(area.getWidth() / 2.0F - 0.5F);
            bar(left, of(view_.level.left), look::meter);
            bar(area.withTrimmedLeft(1.0F), of(view_.level.right), look::meter);
        } else {
            bar(area, of(view_.level.left), look::meter);
        }
        if (view_.level.clipped) {
            g.setColour(parts::to_juce(look::warning));
            g.fillRect(top);
        }
    }

    void mouseDown(const juce::MouseEvent&) override
    {
        if (view_.level.clipped && on_clear_clip) {
            on_clear_clip();
        }
    }

    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override
    {
        const double peak = std::max(view_.level.left.peak_db, view_.level.right.peak_db);
        return {{.role = "meter",
                 .name = getTitle(),
                 .value = view_.notes ? juce::String(view_.note_level > 0.0 ? "notes" : "no notes")
                          : peak <= MeterModel::floor_db ? juce::String("silent")
                                                         : juce::String(peak, 1) + " dB",
                 .bounds = getLocalBounds(),
                 .on = view_.level.clipped}};
    }

private:
    struct Bars {
        int left = 0;
        int right = 0;
        int notes = 0;
        bool clipped = false;
        bool operator==(const Bars&) const = default;
    };
    [[nodiscard]] static int part(const MeterModel::Channel& side)
    {
        return juce::roundToInt(MeterModel::fraction(side.peak_db) * 100.0);
    }

    InputModel::View view_;
    Bars bars_;
};

} // namespace evenflow::app
