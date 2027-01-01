// SPDX-License-Identifier: AGPL-3.0-or-later

#include "cv_jack.hpp"

#include "keyboard_focus.hpp"
#include "parts.hpp"

#include <cmath>
#include <numbers>
#include <utility>

namespace evenflow::app {

namespace {

using Signal = CvPatchModel::Signal;

constexpr float jack_size = 18.0F;
constexpr float plug_size = 20.0F;
constexpr float ring_size = 24.0F;
constexpr float faint = 0.35F;

void fill(juce::Graphics& g, juce::Point<float> middle, float size, bool square)
{
    const auto area = juce::Rectangle<float>(size, size).withCentre(middle);
    if (square) {
        g.fillRoundedRectangle(area, 2.0F);
    } else {
        g.fillEllipse(area);
    }
}

} // namespace

CvJack::CvJack(What what, const juce::String& title) : juce::Button(title), what_(std::move(what))
{
    setTitle(title);
    keep_focus_away(*this);
    setTooltip(title + ". Drag a cable from it, or press it for its menu");
}

Signal CvJack::signal() const noexcept
{
    return output() != nullptr  ? output()->signal
           : input() != nullptr ? input()->signal
                                : Signal::cv;
}

void CvJack::show(const Plug& plug)
{
    if (plug != plug_) {
        plug_ = plug;
        setDescription(plug.text);
        setButtonText(plug.text);
        repaint();
    }
}

void CvJack::show(Offer offer, look::Source kind)
{
    if (offer != offer_ || kind != offered_) {
        offer_ = offer;
        offered_ = kind;
        repaint();
    }
}

void CvJack::show_armed(bool armed)
{
    if (armed != std::exchange(armed_, armed)) {
        setDescription(armed ? "Armed to be recorded" : "");
        repaint();
    }
}

void CvJack::paint_plug(juce::Graphics& g, juce::Rectangle<float> area, Signal signal,
                        const Plug& plug)
{
    const auto middle = area.getCentre();
    const bool square = signal == Signal::gate;
    g.setColour(parts::to_juce(signal == Signal::notes ? look::ink : look::well));
    fill(g, middle, plug_size + 3.0F, square);
    g.setColour(parts::to_juce(look::source_colour(plug.kind)));
    fill(g, middle, plug_size - (signal == Signal::notes ? 1.0F : 0.0F), square);
    g.setColour(parts::to_juce(look::ink_on_light));
    g.setFont(parts::font(look::smallest_text, parts::Weight::bold));
    g.drawText(plug.text, area.expanded(2.0F, 0.0F), juce::Justification::centred, false);
}

void CvJack::paintButton(juce::Graphics& g, bool over, bool)
{
    const auto area = getLocalBounds().toFloat();
    const auto middle = area.getCentre();
    const bool square = signal() == Signal::gate;
    if (offer_ == Offer::refuses) {
        g.beginTransparencyLayer(faint);
    }
    if (plug_.text.isNotEmpty()) {
        paint_plug(g, area, signal(), plug_);
    } else if (signal() == Signal::notes) {
        g.setColour(parts::to_juce(look::nickel));
        g.drawEllipse(juce::Rectangle<float>(jack_size, jack_size).withCentre(middle).reduced(1.0F),
                      2.0F);
        for (int n = 0; n < 5; ++n) { // the five holes, open at the top
            const float turn =
                std::numbers::pi_v<float> * (static_cast<float>(n) / 4.0F);
            fill(g, middle.translated(5.0F * std::cos(turn), 5.0F * std::sin(turn) - 1.0F), 2.6F,
                 false);
        }
    } else {
        g.setColour(parts::to_juce(look::nickel));
        fill(g, middle, square ? jack_size - 2.0F : jack_size, square);
        g.setColour(parts::to_juce(look::well));
        fill(g, middle, square ? 8.0F : 10.0F, square);
    }
    if (offer_ == Offer::refuses) {
        g.endTransparencyLayer();
    }
    if (armed_ && offer_ == Offer::none) {
        g.setColour(parts::to_juce(look::live));
        g.drawEllipse(juce::Rectangle<float>(ring_size, ring_size).withCentre(middle).reduced(1.0F),
                      2.5F);
    }
    if (offer_ == Offer::takes || (over && offer_ == Offer::none)) {
        g.setColour(parts::to_juce(offer_ == Offer::takes ? look::source_colour(offered_)
                                                          : look::edge));
        const auto ring = juce::Rectangle<float>(ring_size, ring_size).withCentre(middle).reduced(1.0F);
        if (square) {
            g.drawRoundedRectangle(ring, 3.0F, 2.0F);
        } else {
            g.drawEllipse(ring, 2.0F);
        }
    }
}

void CvJack::mouseDown(const juce::MouseEvent& event)
{
    dragged_ = false;
    juce::Button::mouseDown(event);
}

void CvJack::mouseDrag(const juce::MouseEvent& event)
{
    if (std::holds_alternative<AnyControl>(what_) || event.mods.isPopupMenu()
        || (!dragged_ && event.getDistanceFromDragStart() < drag_from)) {
        return;
    }
    if (!std::exchange(dragged_, true)) {
        setState(juce::Button::buttonNormal);
    }
    if (on_drag) {
        on_drag(*this, event);
    }
}

void CvJack::mouseUp(const juce::MouseEvent& event)
{
    if (!std::exchange(dragged_, false)) {
        juce::Button::mouseUp(event);
    } else if (on_drop) {
        on_drop(*this, event); // may delete it
    }
}

} // namespace evenflow::app
