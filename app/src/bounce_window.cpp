// SPDX-License-Identifier: AGPL-3.0-or-later

#include "bounce_window.hpp"

#include "keyboard_focus.hpp"
#include "one_off.hpp"
#include "track_text.hpp"

#include <initializer_list>
#include <utility>

namespace evenflow::app {
namespace {

constexpr int margin = 14;
constexpr int gap = 8;
constexpr int row_height = 28;
constexpr int caption_width = 60;

// The items of `taken_` and `goes_`, in this order from 1 on.
constexpr engine::BounceTap taps[] = {engine::BounceTap::before_effects,
                                      engine::BounceTap::after_effects,
                                      engine::BounceTap::after_strip};
constexpr int to_new_track = 1;
constexpr int in_place = 2;

} // namespace

BouncePage::BouncePage(FreezeModel& model) : model_(model)
{
    taken_.addItem("Before effects", 1);
    taken_.addItem("After effects", 2);
    taken_.addItem("After the strip", 3);
    taken_.setSelectedId(2, juce::dontSendNotification);
    goes_.addItem("To a new track", to_new_track);
    goes_.addItem("In place", in_place);
    goes_.setSelectedId(to_new_track, juce::dontSendNotification);
    loop_.addItem("With the tail of the time before", 1);
    loop_.addItem("The first time round", 2);
    loop_.setSelectedId(1, juce::dontSendNotification);
    tail_.setToggleState(true, juce::dontSendNotification);
    what_.setTitle("What");
    loop_.setTitle("Loop");
    taken_.setTitle("Taken");
    goes_.setTitle("Goes");
    message_.setTitle("About the bounce");
    message_.setJustificationType(juce::Justification::topLeft);
    message_.setMinimumHorizontalScale(1.0F);
    for (juce::ComboBox* const box : {&what_, &loop_, &taken_, &goes_}) {
        box->onChange = [this] { show(); };
    }
    tail_.onClick = [this] { show(); };
    cancel_.onClick = [this] { cancel(); };
    bounce_.onClick = [this] { bounce(); };
    for (juce::Component* const child : std::initializer_list<juce::Component*>{
             &what_caption_, &what_, &loop_caption_, &loop_, &taken_caption_, &taken_,
             &goes_caption_, &goes_, &tail_, &message_, &cancel_, &bounce_}) {
        keep_focus_away(*child);
        addAndMakeVisible(*child);
    }
    setSize(400, 330);
}

void BouncePage::begin(BounceOffer offer)
{
    if (rendering_ && model_.busy()) {
        return; // it can be cancelled here
    }
    rendering_ = false;
    offer_ = std::move(offer);
    what_.clear(juce::dontSendNotification);
    const juce::String what = utf8(offer_.what);
    if (offer_.several) {
        what_.addItem(what + ", each by itself", 1);
        what_.addItem(what + " as one", 2);
    } else {
        what_.addItem(what, 1);
    }
    what_.setSelectedId(1, juce::dontSendNotification);
    show();
    startTimerHz(10);
    set_refresh_ms(*this, 100);
}

engine::BounceSettings BouncePage::settings() const
{
    return {.tap = taps[std::max(taken_.getSelectedId(), 1) - 1],
            .in_place = goes_.getSelectedId() == in_place,
            .as_one = what_.getSelectedId() == 2,
            .tail = tail_.getToggleState(),
            .first_pass = loop_.getSelectedId() == 2};
}

void BouncePage::show()
{
    const bool busy = model_.busy();
    const std::string refused =
        busy ? std::string() : model_.bounce_refusal(offer_.choice, settings());
    for (juce::Component* const child : std::initializer_list<juce::Component*>{
             &what_, &taken_, &goes_, &tail_}) {
        child->setEnabled(!busy);
    }
    loop_.setEnabled(!busy && offer_.loops);
    message_.setText(utf8(busy ? model_.progress_words() : refused), juce::dontSendNotification);
    bounce_.setEnabled(!busy && refused.empty());
}

void BouncePage::timerCallback()
{
    if (rendering_ && !model_.busy()) {
        rendering_ = false;
        close();
        return;
    }
    if (rendering_ || model_.busy() || !bounce_.isEnabled()) {
        show();
    }
}

void BouncePage::bounce()
{
    const std::string refused = model_.bounce(offer_.choice, settings());
    rendering_ = model_.busy();
    show();
    if (!rendering_) {
        message_.setText(utf8(refused), juce::dontSendNotification);
    }
}

void BouncePage::cancel()
{
    if (rendering_) {
        model_.cancel();
        rendering_ = false;
    }
    close();
}

void BouncePage::close()
{
    stopTimer();
    if (auto* const window = findParentComponentOfClass<juce::DocumentWindow>()) {
        window->closeButtonPressed();
    }
}

void BouncePage::resized()
{
    auto area = getLocalBounds().reduced(margin);
    for (const auto& [caption, box] :
         {std::pair{&what_caption_, &what_}, std::pair{&loop_caption_, &loop_},
          std::pair{&taken_caption_, &taken_}, std::pair{&goes_caption_, &goes_}}) {
        auto row = area.removeFromTop(row_height);
        caption->setBounds(row.removeFromLeft(caption_width));
        box->setBounds(row);
        area.removeFromTop(gap);
    }
    tail_.setBounds(area.removeFromTop(row_height).withTrimmedLeft(caption_width));
    auto buttons = area.removeFromBottom(row_height);
    cancel_.setBounds(buttons.removeFromLeft(100));
    bounce_.setBounds(buttons.removeFromRight(120));
    area.removeFromBottom(gap);
    message_.setBounds(area);
}

} // namespace evenflow::app
