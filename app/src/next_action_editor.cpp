// SPDX-License-Identifier: AGPL-3.0-or-later

#include "next_action_editor.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include "keyboard_focus.hpp"
#include "track_text.hpp"

#include <evenflow/app/clip_region.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace evenflow::app {

namespace {
constexpr int linked = 1;
constexpr int fixed = 2;
} // namespace

NextActionEditor::NextActionEditor()
    : chance_({.min = 0.0, .max = 100.0, .default_value = 100.0, .unit = "%", .decimals = 0})
{
    on_.setTitle("Next Action");
    on_.setTooltip("What plays by itself after this");
    on_.onClick = [this] { change([this](auto& action) { action.on = on_.getToggleState(); }); };
    a_.setTitle("Next Action A");
    a_.setTooltip("What it does, as often as the chance says");
    a_.on_choice = [this] { change([this](auto& action) { action.a = chosen(a_, action.a); }); };
    chance_.setTitle("Chance of A");
    chance_.setTooltip("How often it does the first; otherwise the second");
    chance_.setSliderStyle(juce::Slider::LinearBar);
    chance_.setRange(0.0, 100.0, 1.0);
    chance_.onValueChange = [this] {
        change([this](auto& action) { action.chance = juce::roundToInt(chance_.getValue()); },
               chance_.gesture());
    };
    b_.setTitle("Next Action B");
    b_.setTooltip("What it does otherwise");
    b_.on_choice = [this] { change([this](auto& action) { action.b = chosen(b_, action.b); }); };
    time_.setTitle("Next Action time");
    time_.setTooltip("After it has played through so many times, or so long after its launch");
    time_.addItem("Played", linked);
    time_.addItem("After", fixed);
    time_.on_choice = [this] {
        change([this](auto& action) { action.fixed = time_.getSelectedId() == fixed; });
    };
    times_.setTitle("Times played");
    times_.setTooltip("How many times it plays through");
    times_.onTextChange = [this] {
        const int times = times_.getText().getIntValue();
        apply_ = std::exchange(typed_apply_, {});
        change([times](auto& action) {
            if (times > 0) {
                action.times = std::min(times, engine::NextAction::max_times);
            }
        });
    };
    length_.setTitle("Time after launch");
    length_.setTooltip("How long after its launch, in bars and beats");
    length_.onTextChange = [this] {
        const auto length =
            clip_region::parse_length(length_.getText().trim().toStdString(), signature_);
        apply_ = std::exchange(typed_apply_, {});
        change([length](auto& action) {
            if (length && *length > 0) {
                action.length = length;
            }
        });
    };
    for (juce::Label* const label : {&times_, &length_}) {
        label->setEditable(true, true, false);
        label->setColour(juce::Label::backgroundColourId, parts::to_juce(look::well));
        label->onEditorShow = [this] { typed_apply_ = apply_; };
    }
    keep_focus_away(on_);
    for (juce::Component* const component : std::initializer_list<juce::Component*>{
             &on_, &a_, &chance_, &b_, &time_, &times_, &length_}) {
        addAndMakeVisible(component);
    }
}

void NextActionEditor::show(const engine::NextAction& action,
                            const engine::TimeSignature& signature, int default_bars,
                            std::vector<GridModel::NextChoiceItem> items, Apply apply)
{
    action_ = action;
    signature_ = signature;
    default_bars_ = default_bars;
    items_ = std::move(items);
    apply_ = std::move(apply);
    show_state();
}

void NextActionEditor::change(const std::function<void(engine::NextAction&)>& how, Gesture gesture)
{
    engine::NextAction action = action_;
    how(action);
    if (action != action_ && apply_) {
        action_ = action;
        apply_(action, gesture);
    }
    show_state();
}

engine::NextAction::Choice NextActionEditor::chosen(const ChoiceBox& box,
                                                    const engine::NextAction::Choice& before) const
{
    const int id = box.getSelectedId();
    return id >= 1 && static_cast<std::size_t>(id) <= items_.size()
               ? items_[static_cast<std::size_t>(id) - 1].choice
               : before;
}

void NextActionEditor::show_choice(ChoiceBox& box, const engine::NextAction::Choice& choice)
{
    juce::StringArray names;
    for (const auto& item : items_) {
        names.add(utf8(item.name));
    }
    const auto found = std::ranges::find(items_, choice, &GridModel::NextChoiceItem::choice);
    if (found != items_.end()) {
        (void)box.offer(names, static_cast<int>(found - items_.begin()) + 1);
    } else if (box.offer(names, 0)) {
        box.show_text("Jump to no Scene"); // it was removed
    }
}

void NextActionEditor::show_state()
{
    on_.setToggleState(action_.on, juce::dontSendNotification);
    show_choice(a_, action_.a);
    show_choice(b_, action_.b);
    chance_.follow(action_.chance);
    time_.follow(action_.fixed ? fixed : linked);
    times_.setVisible(!action_.fixed);
    length_.setVisible(action_.fixed);
    if (!times_.isBeingEdited()) {
        times_.setText(action_.times == 1 ? juce::String("1 time")
                                          : juce::String(action_.times) + " times",
                       juce::dontSendNotification);
    }
    if (!length_.isBeingEdited()) {
        length_.setText(juce::String(clip_region::format_length(
                            action_.length.value_or(default_bars_ * signature_.ticks_per_bar()),
                            signature_)),
                        juce::dontSendNotification);
    }
    for (juce::Component* const component :
         std::initializer_list<juce::Component*>{&a_, &chance_, &b_, &time_, &times_, &length_}) {
        component->setEnabled(action_.on);
    }
}

void NextActionEditor::set_narrow(bool narrow)
{
    narrow_ = narrow;
    resized();
}

void NextActionEditor::paint(juce::Graphics& g)
{
    if (!narrow_) {
        return;
    }
    g.setFont(parts::font());
    g.setColour(parts::to_juce(look::muted));
    for (const auto& [name, box] : {std::pair{"A", &a_}, {"B", &b_}}) {
        g.drawText(name, box->getBounds().withLeft(0).withRight(box->getX()),
                   juce::Justification::centredLeft, false);
    }
}

void NextActionEditor::resized()
{
    constexpr int gap = 4;
    constexpr int chance_width = 56;
    auto area = getLocalBounds();
    const int height = area.getHeight() / (narrow_ ? narrow_rows : wide_rows);
    const auto next_row = [&area, height] {
        return area.removeFromTop(height).withTrimmedBottom(3);
    };
    const auto put_time = [this](juce::Rectangle<int> row) {
        time_.setBounds(row.removeFromLeft((row.getWidth() - gap) / 2));
        row.removeFromLeft(gap);
        times_.setBounds(row);
        length_.setBounds(row);
    };
    auto first = next_row();
    if (narrow_) {
        on_.setBounds(first.removeFromRight(106));
    } else {
        on_.setBounds(first.removeFromLeft(98));
        first.removeFromLeft(gap);
        put_time(first);
    }
    constexpr int letter_width = 14;
    auto a = next_row().withTrimmedLeft(letter_width);
    chance_.setBounds(a.removeFromRight(chance_width));
    a.removeFromRight(gap);
    a_.setBounds(a);
    const auto b = next_row().withTrimmedLeft(letter_width);
    b_.setBounds(narrow_ ? b : b.withTrimmedRight(chance_width + gap));
    if (narrow_) {
        put_time(next_row());
    }
}

} // namespace evenflow::app
