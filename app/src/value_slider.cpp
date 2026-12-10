// SPDX-License-Identifier: AGPL-3.0-or-later

#include "value_slider.hpp"

#include <utility>

namespace evenflow::app {

ValueSlider::ValueSlider(ControlSpec spec) : model_(std::move(spec))
{
    const auto& s = model_.spec();
    setRange(s.min, s.max, 0.0);
    setValue(s.default_value, juce::dontSendNotification);
    // Double-click resets (the user's other way is the same: one gesture).
    setDoubleClickReturnValue(true, s.default_value);
    // The value and unit follow the pointer while dragging.
    setPopupDisplayEnabled(true, true, nullptr);
    setNumDecimalPlacesToDisplay(s.decimals);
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

} // namespace evenflow::app
