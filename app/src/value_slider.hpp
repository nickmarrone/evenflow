// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "control_menu.hpp"
#include "fine_drag.hpp"
#include "painted_parts.hpp"

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/look.hpp>
#include <evenflow/app/undo_history.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <optional>
#include <vector>

namespace evenflow::app {

// The shared widget for a continuous control (UI-21). Wherever the app has
// one, it is a ValueSlider, so they all behave alike:
//   - the user can type a value in the text box, with its unit or an SI prefix; one that is
//     too small for a box opens one over itself, from its right-click menu;
//   - double-clicking resets it to its default;
//   - while it is dragged, a popup shows its value and unit;
//   - a drag starts from the value it has, and goes through the whole range in
//     full_drag_pixels, however long the slider is drawn; with Shift held, which can
//     change while dragging, it moves a tenth of that, and so does the wheel;
//   - the edits of one drag are one undo step (PRJ-30): pass gesture() with them.
// The parsing, range and wording come from ControlModel, so they are tested
// without a window.
class ValueSlider : public juce::Slider, public PaintsParts, public HasControlMenu {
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
        juce::String now{}; // the value it has now, in words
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

    // Says what it has now also where no label beside it does.
    void set_tells_now(bool tells) { tells_now_ = tells; }
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;

    // The size of its value's text, for a number that is shown large. The unit stays small.
    void set_text_points(float points)
    {
        text_points_ = points;
        lookAndFeelChanged(); // makes the text box again
    }
    [[nodiscard]] float text_points() const noexcept { return text_points_; }

    // One notch of the wheel changes the value by this much, a tenth of it with Shift held,
    // and not by a part of the range.
    void set_wheel_step(double step) { wheel_step_ = step; }

    // The drag going on, made when it started; none when the value comes from
    // a typed value, a reset or the keyboard, each of which is a step of its own.
    [[nodiscard]] Gesture gesture() const noexcept { return gesture_; }

    static constexpr int full_drag_pixels = 200;

    // Opens a field over the slider, to type a value in. Return takes it, and so does a
    // click elsewhere; Escape does not.
    void type_value();

    // The arrows move it by a hundredth of its travel, or by what the wheel does, and with
    // Shift by a tenth of that; Return types a value, and Delete goes back to the default.
    bool keyPressed(const juce::KeyPress& key) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void resized() override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override;
    void startedDragging() override { gesture_ = Gesture::start(); }
    void stoppedDragging() override { gesture_ = {}; }

    // Shows `value`, which the model has now, unless the user is moving the slider. One
    // that a Range sets goes on until the pointer moves, and is dragged from there
    // (MOD-24).
    void follow(double value);
    // Where the controller stands that has to pass the value first, and which way it has to go
    // (UI-159): a thin line with an arrow, over all of it. follow() looks for it.
    void show_waiting(const std::optional<double>& at);
    void paintOverChildren(juce::Graphics& g) override;

    juce::String getTextFromValue(double value) override;
    double getValueFromText(const juce::String& text) override;
    // The travel of the slider is the setting's own (ControlSpec::Curve).
    double valueToProportionOfLength(double value) override;
    double proportionOfLengthToValue(double proportion) override;

private:
    // What its menu has besides, before what every control has.
    virtual void add_own_items(juce::PopupMenu&) {}
    [[nodiscard]] bool has_number() const { return getTextBoxPosition() != NoTextBox; }
    void end_typing(bool take);

    ControlModel model_;
    std::unique_ptr<juce::TextEditor> typing_;
    bool menu_open_ = false; // the press that is going on opened it
    Shown mark_;
    bool tells_now_ = false;
    std::optional<double> waits_at_;
    Gesture gesture_;
    FineDrag drag_;
    bool pressed_only_ = false; // the pointer has not moved since
    float text_points_ = look::usual_text;
    double wheel_step_ = 0.0;
};

} // namespace evenflow::app
