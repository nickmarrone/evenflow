// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/undo_history.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// The shared widget for a continuous control (UI-21). Wherever the app has
// one, it is a ValueSlider, so they all behave alike:
//   - the user can type a value in the text box, with its unit or an SI prefix;
//   - double-clicking resets it to its default;
//   - while it is dragged, a popup shows its value and unit;
//   - the edits of one drag are one undo step (PRJ-30): pass gesture() with them.
// The parsing, range and wording come from ControlModel, so they are tested
// without a window.
class ValueSlider final : public juce::Slider {
public:
    explicit ValueSlider(ControlSpec spec);

    // Makes it control something else, at its default.
    void set_spec(ControlSpec spec);

    // The slider's value and text come from here.
    [[nodiscard]] const ControlModel& model() const noexcept { return model_; }

    // The drag going on, made when it started; none when the value comes from
    // a typed value, a reset or the keyboard, each of which is a step of its own.
    [[nodiscard]] Gesture gesture() const noexcept { return gesture_; }

    void startedDragging() override { gesture_ = Gesture::start(); }
    void stoppedDragging() override { gesture_ = {}; }

    // Shows `value`, which the model has now, unless the user is moving the slider.
    void follow(double value)
    {
        if (!isMouseButtonDown()) {
            setValue(value, juce::dontSendNotification);
        }
    }

    juce::String getTextFromValue(double value) override;
    double getValueFromText(const juce::String& text) override;

    // The slider travel matches the modulation travel, even in ratio for a
    // logarithmic setting (S1).
    double proportionOfLengthToValue(double proportion) override;
    double valueToProportionOfLength(double value) override;

private:
    ControlModel model_;
    Gesture gesture_;
};

// Marks a control that has Amounts (MOD-6), and the label beside it that shows
// its value moving: one colour for a value that Offsets move, and another, with
// the control disabled, for one that a Range mapping drives (MOD-5). Without
// either, the label is hidden.
void show_modulation(ValueSlider& control, juce::Label& value, bool modulated, bool driven);
// The same for a switch or a list, which has no track to colour.
void show_modulation(juce::Component& control, juce::Label& value, bool modulated, bool driven);

} // namespace evenflow::app
