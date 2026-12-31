// SPDX-License-Identifier: AGPL-3.0-or-later

#include "value_slider.hpp"

#include "look_and_feel.hpp"
#include "parts.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

ValueSlider::ValueSlider(ControlSpec spec) : model_(ControlSpec{})
{
    set_spec(std::move(spec));
    // The value and unit follow the pointer while dragging.
    setPopupDisplayEnabled(true, true, nullptr);
    setSliderSnapsToMousePosition(false);
    setMouseDragSensitivity(full_drag_pixels);
    // No key makes a drag go by its speed.
    setVelocityModeParameters(1.0, 1, 0.0, false);
    // JUCE leaves sliders out of what Tab goes to (UI-64).
    setWantsKeyboardFocus(true);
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

void ValueSlider::mouseDown(const juce::MouseEvent& event)
{
    menu_open_ = event.mods.isPopupMenu();
    if (menu_open_) {
        juce::PopupMenu menu;
        if (!has_number()) {
            menu.addItem("Type a value...", isEnabled(), false,
                         [self = juce::Component::SafePointer<ValueSlider>(this)] {
                             if (self != nullptr) {
                                 self->type_value();
                             }
                         });
        }
        add_own_items(menu);
        add_control_items(menu);
        if (menu.getNumItems() > 0) {
            menu.showMenuAsync(
                juce::PopupMenu::Options().withTargetComponent(this).withMousePosition());
        }
        return;
    }
    drag_.start(event, event.position);
    pressed_only_ = getSliderStyle() != IncDecButtons;
    juce::Slider::mouseDown(event);
}

void ValueSlider::show_waiting(const std::optional<double>& at)
{
    if (at != waits_at_) {
        waits_at_ = at;
        repaint();
    }
}

void ValueSlider::paintOverChildren(juce::Graphics& g)
{
    if (!waits_at_ || !(isHorizontal() || isVertical())) {
        return;
    }
    const float at = getPositionOfValue(std::clamp(*waits_at_, getMinimum(), getMaximum()));
    const bool up = getValue() > *waits_at_;
    g.setColour(parts::to_juce(look::live));
    juce::Path arrow;
    if (isHorizontal()) {
        const auto height = static_cast<float>(getHeight());
        const float middle = height / 2.0F;
        const float way = up ? 1.0F : -1.0F;
        g.fillRect(at - 0.75F, 1.0F, 1.5F, height - 2.0F);
        arrow.addTriangle(at + way * 2.0F, middle - 4.0F, at + way * 2.0F, middle + 4.0F,
                          at + way * 7.0F, middle);
    } else {
        const auto width = static_cast<float>(getWidth());
        const float middle = width / 2.0F;
        const float way = up ? -1.0F : 1.0F;
        g.fillRect(1.0F, at - 0.75F, width - 2.0F, 1.5F);
        arrow.addTriangle(middle - 4.0F, at + way * 2.0F, middle + 4.0F, at + way * 2.0F, middle,
                          at + way * 7.0F);
    }
    g.fillPath(arrow);
}

void ValueSlider::follow(double value)
{
    show_waiting(controller_waits_at());
    // Another number in the box would close its editor, and lose what is being typed.
    for (const juce::Component* const child : getChildren()) {
        if (const auto* box = dynamic_cast<const juce::Label*>(child);
            box != nullptr && box->isBeingEdited()) {
            return;
        }
    }
    if (isMouseButtonDown()) {
        if (!pressed_only_ || mark_.kind != look::Mark::range) {
            return;
        }
        // JUCE counts the drag from the value at the press.
        const auto way = static_cast<float>(
            getMouseDragSensitivity()
            * (valueToProportionOfLength(value) - valueToProportionOfLength(getValue())));
        drag_.shift(isVertical() ? juce::Point<float>(0.0F, -way) : juce::Point<float>(way, 0.0F));
    }
    setValue(value, juce::dontSendNotification);
}

bool ValueSlider::keyPressed(const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    if (mods.isCommandDown() || mods.isAltDown() || !isEnabled()) {
        return false;
    }
    const bool more = key.isKeyCode(juce::KeyPress::upKey) || key.isKeyCode(juce::KeyPress::rightKey);
    if (more || key.isKeyCode(juce::KeyPress::downKey) || key.isKeyCode(juce::KeyPress::leftKey)) {
        const double fine = mods.isShiftDown() ? static_cast<double>(FineDrag::fine) : 1.0;
        const double now = getValue();
        const double way = more ? 1.0 : -1.0;
        double to = now + way * wheel_step_ * fine;
        if (wheel_step_ <= 0.0) {
            const double travel = valueToProportionOfLength(now) + way * 0.01 * fine;
            to = proportionOfLengthToValue(std::clamp(travel, 0.0, 1.0));
        }
        // No less than what its number shows.
        const double least = std::pow(10.0, -model_.spec().decimals);
        if (std::abs(to - now) < least) {
            to = now + way * least;
        }
        setValue(to, juce::sendNotificationSync);
        return true;
    }
    if (key == juce::KeyPress::returnKey) {
        type_value();
        return true;
    }
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) {
        setValue(model_.spec().default_value, juce::sendNotificationSync);
        return true;
    }
    return false;
}

void ValueSlider::mouseUp(const juce::MouseEvent& event)
{
    if (!menu_open_) {
        juce::Slider::mouseUp(event);
    }
    menu_open_ = false;
}

void ValueSlider::resized()
{
    juce::Slider::resized();
    if (typing_ != nullptr) {
        typing_->setBounds(getLocalBounds());
    }
}

void ValueSlider::type_value()
{
    if (has_number()) {
        showTextBox();
        return;
    }
    typing_ = std::make_unique<juce::TextEditor>();
    typing_->setTitle("Value");
    dress_field(*typing_, true);
    typing_->setText(getTextFromValue(getValue()), juce::dontSendNotification);
    typing_->onReturnKey = [this] { end_typing(true); };
    typing_->onEscapeKey = [this] { end_typing(false); };
    typing_->onFocusLost = [this] { end_typing(true); };
    addAndMakeVisible(*typing_);
    typing_->setBounds(getLocalBounds());
    typing_->selectAll();
    typing_->grabKeyboardFocus();
}

void ValueSlider::end_typing(bool take)
{
    // Letting go of the field takes the focus from it, which comes back here.
    const std::shared_ptr<juce::TextEditor> field(std::move(typing_));
    if (field == nullptr) {
        return;
    }
    const auto text = field->getText();
    field->setVisible(false);
    if (take) {
        setValue(getValueFromText(text), juce::sendNotificationSync);
    }
    // The field is the one that called: it goes once it has returned.
    juce::MessageManager::callAsync([field] {});
}

void ValueSlider::mouseDrag(const juce::MouseEvent& event)
{
    if (menu_open_) {
        return;
    }
    pressed_only_ = false;
    // The buttons only start to drag some way off, which Shift is not to lengthen.
    const bool begins = getSliderStyle() == IncDecButtons && event.getDistanceFromDragStart() < 10;
    juce::Slider::mouseDrag(event.withNewPosition(drag_.move(event, !begins)));
}

void ValueSlider::mouseWheelMove(const juce::MouseEvent& event,
                                 const juce::MouseWheelDetails& wheel)
{
    if (!isScrollWheelEnabled()) {
        juce::Component::mouseWheelMove(event, wheel); // it scrolls what the slider is in
        return;
    }
    if (wheel_step_ > 0.0) {
        if (isEnabled() && !isMouseButtonDown() && wheel.deltaY != 0.0F) {
            const double step = wheel_step_ * (event.mods.isShiftDown() ? static_cast<double>(FineDrag::fine) : 1.0);
            setValue(getValue() + (wheel.deltaY > 0.0F ? step : -step), juce::sendNotificationSync);
        }
        return;
    }
    juce::MouseWheelDetails turned = wheel;
    if (event.mods.isShiftDown()) {
        turned.deltaX *= FineDrag::fine;
        turned.deltaY *= FineDrag::fine;
    }
    juce::Slider::mouseWheelMove(event, turned);
}

std::vector<PaintedPart> ValueSlider::painted_parts() const
{
    std::vector<PaintedPart> parts;
    if (tells_now_ && mark_.now.isNotEmpty()) {
        parts.push_back({.role = "marker", .name = getTitle() + " now", .value = mark_.now,
                         .bounds = getLocalBounds()});
    }
    if (waits_at_) {
        parts.push_back({.role = "marker", .name = getTitle() + " controller",
                         .value = juce::String(model_.display(*waits_at_)),
                         .bounds = getLocalBounds()});
    }
    return parts;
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

double ValueSlider::valueToProportionOfLength(double value)
{
    const ControlSpec& spec = model_.spec();
    if (!(spec.max > spec.min)) {
        return juce::Slider::valueToProportionOfLength(value);
    }
    const double held = std::clamp(value, spec.min, spec.max);
    if (spec.curve == ControlSpec::Curve::logarithmic && spec.min > 0.0) {
        return std::log(held / spec.min) / std::log(spec.max / spec.min);
    }
    if (spec.curve == ControlSpec::Curve::cubic) {
        return std::cbrt((held - spec.min) / (spec.max - spec.min));
    }
    if (spec.curve == ControlSpec::Curve::centred_cubic) {
        return 0.5 + 0.5 * std::cbrt(2.0 * (held - spec.min) / (spec.max - spec.min) - 1.0);
    }
    return juce::Slider::valueToProportionOfLength(value);
}

double ValueSlider::proportionOfLengthToValue(double proportion)
{
    const ControlSpec& spec = model_.spec();
    const double travel = std::clamp(proportion, 0.0, 1.0);
    if (spec.curve == ControlSpec::Curve::logarithmic && spec.min > 0.0 && spec.max > spec.min) {
        return spec.min * std::pow(spec.max / spec.min, travel);
    }
    if (spec.curve == ControlSpec::Curve::cubic) {
        return spec.min + (spec.max - spec.min) * travel * travel * travel;
    }
    if (spec.curve == ControlSpec::Curve::centred_cubic) {
        const double out = 2.0 * travel - 1.0;
        return spec.min + (spec.max - spec.min) * (0.5 + 0.5 * out * out * out);
    }
    return juce::Slider::proportionOfLengthToValue(proportion);
}

} // namespace evenflow::app
