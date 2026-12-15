// SPDX-License-Identifier: AGPL-3.0-or-later

#include "value_slider.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

ValueSlider::ValueSlider(ControlSpec spec) : model_(ControlSpec{})
{
    set_spec(std::move(spec));
    // The value and unit follow the pointer while dragging.
    setPopupDisplayEnabled(true, true, nullptr);
}

void ValueSlider::set_spec(ControlSpec spec)
{
    model_ = ControlModel(std::move(spec));
    const auto& s = model_.spec();
    setRange(s.min, s.max, 0.0);
    setValue(s.default_value, juce::dontSendNotification);
    // Double-click resets (the user's other way is the same: one gesture).
    setDoubleClickReturnValue(true, s.default_value);
    setNumDecimalPlacesToDisplay(s.decimals);
    updateText(); // the same value may have another unit now
}

juce::String ValueSlider::getTextFromValue(double value)
{
    return juce::String(model_.display(value));
}

double ValueSlider::getValueFromText(const juce::String& text)
{
    // Text that is not a value leaves the control where it is.
    ControlModel parsed(model_.spec());
    parsed.set_value(getValue());
    parsed.set_text(text.toStdString());
    return parsed.value();
}

double ValueSlider::proportionOfLengthToValue(double proportion)
{
    proportion = std::clamp(proportion, 0.0, 1.0);
    const ControlSpec& spec = model_.spec();
    switch (spec.curve) {
    case ControlSpec::Curve::linear: return spec.min + proportion * (spec.max - spec.min);
    case ControlSpec::Curve::logarithmic:
        return spec.min > 0.0 && spec.max > spec.min
                   ? spec.min * std::pow(spec.max / spec.min, proportion)
                   : spec.min + proportion * (spec.max - spec.min);
    case ControlSpec::Curve::cubic:
        return spec.min + (spec.max - spec.min) * proportion * proportion * proportion;
    }
    return spec.min + proportion * (spec.max - spec.min);
}

double ValueSlider::valueToProportionOfLength(double value)
{
    const ControlSpec& spec = model_.spec();
    const double span = spec.max - spec.min;
    if (span <= 0.0) {
        return 0.0;
    }
    const double part = std::clamp((value - spec.min) / span, 0.0, 1.0);
    switch (spec.curve) {
    case ControlSpec::Curve::linear: return part;
    case ControlSpec::Curve::logarithmic:
        return spec.min > 0.0 && value > 0.0
                   ? std::clamp(std::log(value / spec.min) / std::log(spec.max / spec.min), 0.0, 1.0)
                   : 0.0;
    case ControlSpec::Curve::cubic: return std::cbrt(part);
    }
    return part;
}

void show_modulation(juce::Component& control, juce::Label& value, bool modulated, bool driven)
{
    value.setVisible(modulated || driven);
    value.setColour(juce::Label::textColourId,
                    driven ? juce::Colours::violet : juce::Colours::cyan);
    value.setTooltip(driven ? "The value now, as a Range mapping sets it in place of the control"
                            : "The value now, as its modulation moves it");
    control.setEnabled(!driven);
    control.setAlpha(driven ? 0.55f : 1.0f);
}

void show_modulation(ValueSlider& control, juce::Label& value, bool modulated, bool driven)
{
    show_modulation(static_cast<juce::Component&>(control), value, modulated, driven);
    control.setColour(juce::Slider::trackColourId,
                      driven      ? juce::Colours::darkviolet
                      : modulated ? juce::Colours::darkcyan
                                  : control.getLookAndFeel().findColour(
                                        juce::Slider::trackColourId));
}

} // namespace evenflow::app
