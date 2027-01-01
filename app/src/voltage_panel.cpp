// SPDX-License-Identifier: AGPL-3.0-or-later

#include "voltage_panel.hpp"

#include "one_off.hpp"
#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>

namespace evenflow::app {

namespace {

constexpr int margin = 12;
constexpr int row_height = 26;
constexpr int caption_width = 84;
constexpr std::array ways{VoltageModel::As::lane, VoltageModel::As::clip, VoltageModel::As::audio};

juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str());
}

} // namespace

VoltagePanel::VoltagePanel(ProjectSession& session, ModulationModel& modulation)
    : model_(session, modulation)
{
    setTitle("Recording a voltage");
    title_.setTitle("Voltage that is recorded");
    title_.setFont(parts::font(look::usual_text, parts::Weight::bold));
    about_.setTitle("About this way to record");
    mono_.setTitle("About its cables");
    for (juce::Label* const label :
         {&as_caption_, &into_caption_, &about_, &fast_, &copies_caption_, &copies_about_, &mono_}) {
        label->setFont(parts::font());
        label->setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    }
    for (juce::Label* const label : {&title_, &as_caption_, &into_caption_, &about_, &fast_,
                                     &copies_caption_, &copies_about_, &mono_}) {
        label->setBorderSize({0, 0, 0, 0});
        label->setMinimumHorizontalScale(0.8F);
        addAndMakeVisible(*label);
    }
    const auto join = [](auto& buttons) {
        for (std::size_t n = 0; n < buttons.size(); ++n) {
            buttons[n].setConnectedEdges(
                (n > 0 ? juce::Button::ConnectedOnLeft : 0)
                | (n + 1 < buttons.size() ? juce::Button::ConnectedOnRight : 0));
        }
    };
    as_[0].setButtonText("Lane");
    as_[1].setButtonText("Clip Modulation");
    as_[2].setButtonText("Audio");
    for (std::size_t n = 0; n < as_.size(); ++n) {
        as_[n].onClick = [this, n] {
            model_.set_as(ways[n]);
            look();
        };
        addAndMakeVisible(as_[n]);
    }
    join(as_);
    copies_[0].setButtonText("One");
    copies_[1].setButtonText("Per voice");
    for (std::size_t n = 0; n < copies_.size(); ++n) {
        copies_[n].onClick = [this, n] {
            done(model_.set_per_voice(n == 1));
            look();
        };
        addAndMakeVisible(copies_[n]);
    }
    join(copies_);
    into_.setTitle("Record into");
    into_.on_choice = [this] {
        model_.choose(static_cast<std::size_t>(std::max(into_.getSelectedId() - 1, 0)));
        look();
    };
    addAndMakeVisible(into_);
    armed_.setTooltip("Record takes it down with everything else");
    armed_.onClick = [this] {
        done(model_.set_armed(armed_.getToggleState()));
        look();
    };
    addAndMakeVisible(armed_);
}

VoltagePanel::~VoltagePanel()
{
    juce::Desktop::getInstance().removeGlobalMouseListener(this);
}

void VoltagePanel::done(const std::string& message)
{
    if (!message.empty() && on_message) {
        on_message(message);
    }
}

void VoltagePanel::open(const engine::ModulationSource& output,
                        const ModulationModel::Target& target)
{
    model_.open(output, target);
    if (!isVisible()) {
        had_focus_ = juce::Component::getCurrentlyFocusedComponent();
        juce::Desktop::getInstance().addGlobalMouseListener(this);
    }
    look();
    setVisible(true);
    toFront(false);
    armed_.grabKeyboardFocus();
    startTimerHz(5);
    set_refresh_ms(*this, 200);
}

void VoltagePanel::close()
{
    if (!isVisible()) {
        return;
    }
    stopTimer();
    juce::Desktop::getInstance().removeGlobalMouseListener(this);
    const bool focused = hasKeyboardFocus(true);
    setVisible(false);
    if (focused && had_focus_ != nullptr) {
        had_focus_->grabKeyboardFocus();
    }
}

void VoltagePanel::mouseDown(const juce::MouseEvent& event)
{
    // A click on its open list is not one in the window.
    if (isVisible() && event.eventComponent != this && !isParentOf(event.eventComponent)
        && event.eventComponent->getTopLevelComponent() == getTopLevelComponent()) {
        close();
    }
}

bool VoltagePanel::keyPressed(const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey) {
        return false;
    }
    close();
    return true;
}

void VoltagePanel::timerCallback()
{
    look();
}

void VoltagePanel::look()
{
    const std::string title = model_.title();
    if (title.empty()) {
        close(); // its module is gone
        return;
    }
    title_.setText(utf8(title), juce::dontSendNotification);
    for (std::size_t n = 0; n < as_.size(); ++n) {
        as_[n].setToggleState(model_.as() == ways[n], juce::dontSendNotification);
    }
    if (!into_.isPopupActive()) {
        std::vector<std::string> names = model_.into();
        const int chosen = names.empty() ? 0 : static_cast<int>(model_.chosen()) + 1;
        if (names != into_names_) {
            juce::StringArray items;
            for (const std::string& name : names) {
                items.add(utf8(name));
            }
            if (into_.offer(items, chosen)) {
                into_names_ = std::move(names);
            }
        } else {
            into_.follow(chosen);
        }
        into_.setEnabled(!into_names_.empty());
    }
    about_.setText(utf8(model_.about()), juce::dontSendNotification);
    fast_.setVisible(model_.as() != VoltageModel::As::audio);
    armed_.setToggleState(model_.armed(), juce::dontSendNotification);
    armed_.setEnabled(model_.armed() || !into_names_.empty());
    const std::optional<bool> per_voice = model_.per_voice();
    copies_caption_.setVisible(per_voice.has_value());
    copies_about_.setVisible(per_voice.has_value());
    for (std::size_t n = 0; n < copies_.size(); ++n) {
        copies_[n].setVisible(per_voice.has_value());
        copies_[n].setToggleState(per_voice == (n == 1), juce::dontSendNotification);
    }
    mono_.setText(utf8(model_.mono()), juce::dontSendNotification);
}

void VoltagePanel::paint(juce::Graphics& g)
{
    parts::paint_shape(g, getLocalBounds().toFloat(), {.fill = look::panel, .outline = look::edge});
}

void VoltagePanel::resized()
{
    auto area = getLocalBounds().reduced(margin);
    const auto row = [&area] {
        auto line = area.removeFromTop(row_height);
        area.removeFromTop(4);
        return line.withSizeKeepingCentre(line.getWidth(), 24);
    };
    auto line = row();
    armed_.setBounds(line.removeFromRight(84));
    title_.setBounds(line);
    line = row();
    as_caption_.setBounds(line.removeFromLeft(caption_width));
    as_[0].setBounds(line.removeFromLeft(56));
    as_[1].setBounds(line.removeFromLeft(116));
    as_[2].setBounds(line.removeFromLeft(60));
    line = row();
    into_caption_.setBounds(line.removeFromLeft(caption_width));
    into_.setBounds(line.removeFromLeft(232));
    about_.setBounds(area.removeFromTop(20));
    fast_.setBounds(area.removeFromTop(20));
    area.removeFromTop(4);
    line = row();
    copies_caption_.setBounds(line.removeFromLeft(caption_width));
    copies_[0].setBounds(line.removeFromLeft(50));
    copies_[1].setBounds(line.removeFromLeft(76));
    line.removeFromLeft(8);
    copies_about_.setBounds(line);
    mono_.setBounds(area.removeFromTop(20));
}

} // namespace evenflow::app
