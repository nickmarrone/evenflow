// SPDX-License-Identifier: AGPL-3.0-or-later

#include "record_panel.hpp"

#include "parts.hpp"

namespace evenflow::app {

RecordPanel::RecordPanel(ProjectSession& session) : session_(session)
{
    setTitle("Record settings");
    title_.setFont(parts::font(look::usual_text, parts::Weight::bold));
    armed_.setJustificationType(juce::Justification::centredRight);
    for (juce::Label* const label : {&armed_, &adds_notes_help_}) {
        label->setFont(parts::font());
        label->setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    }
    for (juce::Label* const label : {&title_, &armed_, &adds_notes_help_}) {
        label->setBorderSize({0, 0, 0, 0});
        addAndMakeVisible(label);
    }
    adds_notes_.setTooltip("What is played on armed MIDI Tracks is added to their clips on the "
                           "Timeline, which sound on, and does not take their place");
    adds_notes_.onClick = [this] {
        session_.recorder().set_adds_notes(adds_notes_.getToggleState());
    };
    addAndMakeVisible(adds_notes_);
    disarm_.setTooltip("Disarms every track");
    disarm_.onClick = [this] {
        session_.inputs().disarm_all();
        show_state();
    };
    addAndMakeVisible(disarm_);
}

RecordPanel::~RecordPanel()
{
    juce::Desktop::getInstance().removeGlobalMouseListener(this);
}

void RecordPanel::open()
{
    if (isVisible()) {
        return;
    }
    had_focus_ = juce::Component::getCurrentlyFocusedComponent();
    show_state();
    setVisible(true);
    toFront(false);
    adds_notes_.grabKeyboardFocus();
    juce::Desktop::getInstance().addGlobalMouseListener(this);
    startTimerHz(10);
}

void RecordPanel::close()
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
    if (on_closed) {
        on_closed();
    }
}

void RecordPanel::mouseDown(const juce::MouseEvent& event)
{
    if (event.eventComponent != this && !isParentOf(event.eventComponent)
        && event.eventComponent->getProperties()["opens"] != juce::var("Record settings")) {
        close();
    }
}

bool RecordPanel::keyPressed(const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey) {
        return false;
    }
    close();
    return true;
}

void RecordPanel::timerCallback()
{
    show_state();
}

void RecordPanel::show_state()
{
    const auto armed = static_cast<int>(session_.inputs().armed_count());
    armed_.setText(armed == 0   ? juce::String("No track is armed")
                   : armed == 1 ? juce::String("1 track is armed")
                                : juce::String(armed) + " tracks are armed",
                   juce::dontSendNotification);
    disarm_.setEnabled(armed > 0);
    adds_notes_.setToggleState(session_.recorder().adds_notes(), juce::dontSendNotification);
}

void RecordPanel::paint(juce::Graphics& g)
{
    parts::paint_shape(g, getLocalBounds().toFloat(),
                       {.fill = look::panel, .outline = look::ink, .line_width = 2.0F});
    g.setColour(parts::to_juce(look::line));
    g.fillRect(1, height - 50, getWidth() - 2, 1);
}

void RecordPanel::resized()
{
    auto area = getLocalBounds().reduced(14, 12);
    auto head = area.removeFromTop(20);
    title_.setBounds(head.removeFromLeft(80));
    armed_.setBounds(head);
    area.removeFromTop(10);
    adds_notes_.setBounds(area.removeFromTop(24));
    adds_notes_help_.setBounds(area.removeFromTop(18));
    disarm_.setBounds(area.removeFromBottom(26).withWidth(92));
}

} // namespace evenflow::app
