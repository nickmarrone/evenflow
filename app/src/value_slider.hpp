// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "fine_drag.hpp"

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/look.hpp>
#include <evenflow/app/undo_history.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// The shared widget for a continuous control (UI-21). Wherever the app has
// one, it is a ValueSlider, so they all behave alike:
//   - the user can type a value in the text box, with its unit or an SI prefix;
//   - double-clicking resets it to its default;
//   - while it is dragged, a popup shows its value and unit;
//   - a drag starts from the value it has, and goes through the whole range in
//     full_drag_pixels, however long the slider is drawn; with Shift held, which can
//     change while dragging, it moves a tenth of that, and so does the wheel;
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

    // What moves the control beside the hand, and where it moves it: a span of the
    // slider's travel, from 0 to 1. Only shown (AppLookAndFeel).
    struct Shown {
        look::Mark kind = look::Mark::none;
        look::Source source = look::Source::note;
        double from = 0.0;
        double to = 0.0;
        friend bool operator==(const Shown&, const Shown&) = default;
    };
    void set_mark(const Shown& mark)
    {
        if (mark != mark_) {
            mark_ = mark;
            repaint();
        }
    }
    [[nodiscard]] const Shown& mark() const noexcept { return mark_; }

    // The drag going on, made when it started; none when the value comes from
    // a typed value, a reset or the keyboard, each of which is a step of its own.
    [[nodiscard]] Gesture gesture() const noexcept { return gesture_; }

    static constexpr int full_drag_pixels = 200;

    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override;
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
    // The travel of the slider is the setting's own (ControlSpec::Curve).
    double valueToProportionOfLength(double value) override;
    double proportionOfLengthToValue(double proportion) override;

private:
    ControlModel model_;
    Shown mark_;
    Gesture gesture_;
    FineDrag drag_;
};

} // namespace evenflow::app
