// SPDX-License-Identifier: AGPL-3.0-or-later

#include "crossfade_panel.hpp"

#include "parts.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/engine/crossfader.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int margin = 10;

struct Sizes {
    int cue;       // the line of the cue's volume and Mix
    int fader;     // the crossfader's
    int letter;    // the room of A and of B
    float letters; // their size
    float handle_width;
    float handle_height;
    float groove;
};
constexpr Sizes usual{.cue = 30, .fader = 32, .letter = 18, .letters = 16.0F,
                      .handle_width = 18.0F, .handle_height = 24.0F, .groove = 6.0F};
constexpr Sizes in_perform{.cue = 38, .fader = 50, .letter = 24, .letters = 22.0F,
                           .handle_width = 30.0F, .handle_height = 40.0F, .groove = 10.0F};

const Sizes& sizes(bool large) { return large ? in_perform : usual; }

ControlSpec cue_mix_control()
{
    return {.min = 0.0, .max = 100.0, .default_value = 0.0, .unit = "%", .decimals = 0};
}

} // namespace

CrossfadePanel::Fader::Fader(MixerModel& model)
    : ValueSlider(MixerModel::crossfader_control()), model_(model)
{
    setTitle("Crossfader");
    setSliderStyle(juce::Slider::LinearHorizontal);
    setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    set_tells_now(true);
    setTooltip("Fades from the tracks on A to those on B (double-click for the middle). "
               "The right button has its curve");
}

void CrossfadePanel::Fader::resized()
{
    ValueSlider::resized();
    setMouseDragSensitivity(
        std::max(1, getWidth() - juce::roundToInt(sizes(large).handle_width)));
}

void CrossfadePanel::Fader::paint(juce::Graphics& g)
{
    const Sizes& size = sizes(large);
    const auto area = getLocalBounds().toFloat();
    const float middle = area.getCentreY();
    const auto at = [&](double part) {
        return area.getX() + size.handle_width / 2.0F
               + static_cast<float>(part) * (area.getWidth() - size.handle_width);
    };
    const auto groove = area.withSizeKeepingCentre(area.getWidth(), size.groove);
    parts::paint_shape(g, groove, {.fill = look::well, .outline = look::edge});
    const Shown& moved = mark();
    if (moved.kind != look::Mark::none) {
        auto style = look::slider(moved.kind, moved.source, true);
        style.handle.reset(); // its own is below
        parts::paint_slider(g, area.reduced(size.handle_width / 2.0F, 0.0F), style,
                            {.from = moved.from, .to = moved.to});
    }
    g.setColour(parts::to_juce(look::muted));
    g.fillRect(at(0.5) - 0.5F, middle - size.groove - 7.0F, 1.0F, 2.0F * size.groove + 14.0F);
    const auto handle = juce::Rectangle<float>(size.handle_width, size.handle_height)
                            .withCentre({at(valueToProportionOfLength(getValue())), middle});
    parts::paint_shape(g, handle, {.fill = isEnabled() ? look::ink : look::muted});
    g.setColour(parts::to_juce(look::ink_on_light));
    g.fillRect(handle.withSizeKeepingCentre(2.0F, size.handle_height - 8.0F));
}

void CrossfadePanel::Fader::add_own_items(juce::PopupMenu& menu)
{
    using Curve = engine::CrossfadeCurve;
    const juce::Component::SafePointer<Fader> self(this);
    menu.addSectionHeader("Curve");
    for (const auto& [curve, name] :
         {std::pair{Curve::even_power, "Even power"}, {Curve::straight, "Straight"},
          {Curve::cut, "Cut"}}) {
        menu.addItem(name, true, model_.crossfader().curve == curve, [self, chosen = curve] {
            if (self != nullptr) {
                self->model_.set_crossfade_curve(chosen);
            }
        });
    }
}

CrossfadePanel::CrossfadePanel(MixerModel& model, ModulationModel& modulation)
    : model_(model), modulation_(modulation), fader_(model),
      volume_(MixerModel::volume_control()), mix_(cue_mix_control())
{
    fader_.onValueChange = [this] {
        model_.set_crossfader(MixerModel::pan_from_control(fader_.getValue()), fader_.gesture());
    };
    modulated_.map.setTitle("Map crossfader");
    modulated_.map.setTooltip("Modulates the crossfader with the CV picked");
    modulated_.map.onClick = [this] {
        if (const std::string refusal = modulation_.click_crossfader(); on_message) {
            on_message(refusal);
        }
    };
    addAndMakeVisible(fader_);
    addChildComponent(modulated_.tag);
    addChildComponent(modulated_.map);

    volume_.setTitle("Cue volume");
    volume_.setTooltip("How loud the cue output is (double-click to reset to 0 dB)");
    volume_.onValueChange = [this] {
        model_.set_cue_volume_db(MixerModel::volume_from_control(volume_.getValue()));
    };
    mix_.setTitle("Cue Mix");
    mix_.setTooltip("What the cue output has: only what is cued at the left, only Main at the right");
    mix_.onValueChange = [this] { model_.set_cue_mix(mix_.getValue() / 100.0); };
    for (ValueSlider* const slider : {&volume_, &mix_}) {
        slider->setSliderStyle(juce::Slider::LinearHorizontal);
        slider->setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        slider->set_tells_now(true);
        addChildComponent(slider);
    }
    for (const auto& [label, text] : {std::pair{&volume_name_, "Cue"}, {&mix_name_, "Mix"}}) {
        label->setText(text, juce::dontSendNotification);
        label->setColour(juce::Label::textColourId, parts::to_juce(look::muted));
        label->setBorderSize({});
        addChildComponent(label);
    }
    show_state();
}

int CrossfadePanel::wanted_height() const
{
    const Sizes& size = sizes(large_);
    return size.fader + (model_.can_cue() ? size.cue : 0);
}

void CrossfadePanel::show_large(bool large)
{
    if (std::exchange(large_, large) != large) {
        fader_.large = large;
        resized();
        repaint();
    }
}

void CrossfadePanel::show_state()
{
    if (const bool cue = model_.can_cue(); std::exchange(cue_, cue) != cue) {
        resized();
    }
    volume_.follow(MixerModel::control_from_volume(model_.cue_volume_db()));
    mix_.follow(100.0 * model_.cue_mix());
    const ControlModulation moved = model_.crossfader_modulation().in_units(
        [](double at) { return MixerModel::control_from_pan(at); });
    fader_.follow(moved.shown(MixerModel::control_from_pan(model_.crossfader().position)));
    if (modulated_.show(
            fader_, moved, [this](double at) { return fader_.getTextFromValue(at); },
            modulation_.mapping())) {
        resized();
    }
}

void CrossfadePanel::paint(juce::Graphics& g)
{
    parts::paint_shape(g, getLocalBounds().toFloat(), {.fill = look::bar}, 4.0F);
    const Sizes& size = sizes(large_);
    g.setColour(parts::to_juce(look::ink));
    g.setFont(parts::font(size.letters, parts::Weight::bold));
    const auto line = getLocalBounds().removeFromBottom(size.fader).reduced(margin, 0);
    g.drawText("A", line, juce::Justification::centredLeft, false);
    g.drawText("B", line, juce::Justification::centredRight, false);
}

void CrossfadePanel::resized()
{
    const Sizes& size = sizes(large_);
    auto area = getLocalBounds().reduced(margin, 0);
    const auto line = area.removeFromBottom(size.fader).reduced(size.letter, 0);
    modulated_.place(fader_, line.withSizeKeepingCentre(
                                 line.getWidth(), juce::roundToInt(size.handle_height) + 2));
    for (juce::Component* const part :
         std::initializer_list<juce::Component*>{&volume_name_, &volume_, &mix_name_, &mix_}) {
        part->setVisible(cue_);
    }
    const int half = (area.getWidth() - 14) / 2;
    area = area.removeFromTop(size.cue).withSizeKeepingCentre(area.getWidth(), 24);
    const auto font = parts::font(large_ ? 15.0F : look::usual_text);
    for (const auto& [name, slider] :
         {std::pair{&volume_name_, &volume_}, {&mix_name_, &mix_}}) {
        auto place = area.removeFromLeft(half);
        area.removeFromLeft(14);
        name->setFont(font);
        name->setBounds(place.removeFromLeft(30));
        slider->setBounds(place);
    }
}

} // namespace evenflow::app
