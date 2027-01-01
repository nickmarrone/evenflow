// SPDX-License-Identifier: AGPL-3.0-or-later

#include "record_panel.hpp"

#include "one_off.hpp"
#include "parts.hpp"

#include <algorithm>

namespace evenflow::app {

RecordPanel::RecordPanel(ProjectSession& session) : session_(session)
{
    setTitle("Record settings");
    title_.setFont(parts::font(look::usual_text, parts::Weight::bold));
    armed_.setJustificationType(juce::Justification::centredRight);
    for (juce::Label* const label :
         {&armed_, &count_in_help_, &length_help_, &punches_help_, &adds_notes_help_}) {
        label->setFont(parts::font());
        label->setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    }
    count_in_.setFont(parts::font());
    length_.setFont(parts::font());
    for (juce::Label* const label : {&title_, &armed_, &count_in_, &count_in_help_,
                                     &length_, &length_help_,
                                     &punches_help_, &adds_notes_help_}) {
        label->setBorderSize({0, 0, 0, 0});
        addAndMakeVisible(label);
    }
    for (std::size_t n = 0; n < count_ins_.size(); ++n) {
        const int bars = engine::RecordSettings::count_ins[n];
        juce::TextButton& button = count_ins_[n];
        button.setButtonText(bars == 0 ? juce::String("Off") : juce::String(bars));
        button.setTitle(bars == 0   ? juce::String("No count-in")
                        : bars == 1 ? juce::String("Count-in of 1 bar")
                                    : "Count-in of " + juce::String(bars) + " bars");
        button.setTooltip(bars == 0 ? "Play starts at once"
                                    : "The metronome counts so many bars before Play starts, "
                                      "when Record is on and a track is armed");
        button.setConnectedEdges(
            (n > 0 ? juce::Button::ConnectedOnLeft : 0)
            | (n + 1 < count_ins_.size() ? juce::Button::ConnectedOnRight : 0));
        button.onClick = [this, bars] {
            session_.recorder().set_count_in(bars);
            show_state();
        };
        addAndMakeVisible(button);
    }
    for (std::size_t n = 0; n < lengths_.size(); ++n) {
        const int bars = engine::RecordSettings::slot_lengths[n];
        juce::TextButton& button = lengths_[n];
        button.setButtonText(bars == 0 ? juce::String("Open") : juce::String(bars));
        button.setTitle(bars == 0   ? juce::String("Record length open")
                        : bars == 1 ? juce::String("Record length 1 bar")
                                    : "Record length " + juce::String(bars) + " bars");
        button.setTooltip(bars == 0 ? "What is recorded into a Slot ends when its control is "
                                      "pressed again"
                                    : "What is recorded into a Slot ends by itself after so many "
                                      "bars, and plays");
        button.setConnectedEdges(
            (n > 0 ? juce::Button::ConnectedOnLeft : 0)
            | (n + 1 < lengths_.size() ? juce::Button::ConnectedOnRight : 0));
        button.onClick = [this, bars] {
            session_.slots().set_bars(bars);
            show_state();
        };
        addAndMakeVisible(button);
    }
    punches_.setTooltip("Record takes only what lies inside the loop range, whether Loop is on "
                        "or not");
    punches_.onClick = [this] {
        session_.recorder().set_punches(punches_.getToggleState());
        show_state();
    };
    addAndMakeVisible(punches_);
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
    const auto chosen = std::ranges::find_if(
        count_ins_, [](const juce::TextButton& button) { return button.getToggleState(); });
    (chosen != count_ins_.end() ? *chosen : count_ins_.front()).grabKeyboardFocus();
    juce::Desktop::getInstance().addGlobalMouseListener(this);
    startTimerHz(10);
    set_refresh_ms(*this, 100);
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
    const engine::RecordSettings& settings = session_.recorder().settings();
    for (std::size_t n = 0; n < count_ins_.size(); ++n) {
        count_ins_[n].setToggleState(settings.count_in == engine::RecordSettings::count_ins[n],
                                     juce::dontSendNotification);
    }
    for (std::size_t n = 0; n < lengths_.size(); ++n) {
        lengths_[n].setToggleState(settings.slot_bars == engine::RecordSettings::slot_lengths[n],
                                   juce::dontSendNotification);
    }
    punches_.setToggleState(settings.punches, juce::dontSendNotification);
    adds_notes_.setToggleState(settings.adds_notes, juce::dontSendNotification);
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
    auto count_in = area.removeFromTop(26);
    auto choices = count_in.removeFromRight(144);
    for (juce::TextButton& button : count_ins_) {
        button.setBounds(choices.removeFromLeft(36));
    }
    count_in_.setBounds(count_in);
    count_in_help_.setBounds(area.removeFromTop(18));
    area.removeFromTop(4);
    auto length = area.removeFromTop(26);
    auto bars = length.removeFromRight(170);
    for (std::size_t n = 0; n < lengths_.size(); ++n) {
        lengths_[n].setBounds(bars.removeFromLeft(n == 0 ? 45 : 25));
    }
    length_.setBounds(length);
    length_help_.setBounds(area.removeFromTop(18));
    area.removeFromTop(4);
    punches_.setBounds(area.removeFromTop(24));
    punches_help_.setBounds(area.removeFromTop(18));
    adds_notes_.setBounds(area.removeFromTop(24));
    adds_notes_help_.setBounds(area.removeFromTop(18));
    disarm_.setBounds(area.removeFromBottom(26).withWidth(92));
}

} // namespace evenflow::app
