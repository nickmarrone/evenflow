// SPDX-License-Identifier: AGPL-3.0-or-later

#include "focus_keeper.hpp"

#include <limits>

namespace evenflow::app {

namespace {

// So that a view that is made anew can first put the keys back itself.
constexpr int wait_ms = 100;

int distance(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return a.getCentre().getDistanceFrom(b.getCentre());
}

} // namespace

FocusKeeper::FocusKeeper()
{
    juce::Desktop::getInstance().addFocusChangeListener(this);
}

FocusKeeper::~FocusKeeper()
{
    juce::Desktop::getInstance().removeFocusChangeListener(this);
}

void FocusKeeper::globalFocusChanged(juce::Component* focused)
{
    if (focused == nullptr) {
        startTimer(wait_ms);
        returns_.set(window_ != nullptr);
        return;
    }
    stopTimer();
    returns_.set(false);
    // Not in a menu, which is a window of its own for as long as it is open.
    auto* const window = focused->getTopLevelComponent();
    if (dynamic_cast<juce::ResizableWindow*>(window) != nullptr) {
        window_ = window;
        at_ = window->getLocalArea(focused, focused->getLocalBounds());
    }
}

void FocusKeeper::timerCallback()
{
    returns_.set(false); // now, or else when the window has them again
    if (window_ == nullptr || juce::Component::getCurrentlyFocusedComponent() != nullptr) {
        stopTimer();
        return;
    }
    const auto* const peer = window_->getPeer();
    if (peer == nullptr || !peer->isFocused() || window_->isCurrentlyBlockedByAnotherModalComponent()
        || juce::Component::isMouseButtonDownAnywhere()) {
        return; // until the window has them again
    }
    stopTimer();
    juce::Component* nearest = nullptr;
    int least = std::numeric_limits<int>::max();
    for (juce::Component* const part : juce::KeyboardFocusTraverser().getAllComponents(window_)) {
        if (dynamic_cast<const juce::TextEditor*>(part) != nullptr || !part->isShowing()
            || !part->isEnabled()) {
            continue;
        }
        const int away = distance(window_->getLocalArea(part, part->getLocalBounds()), at_);
        if (away < least) {
            least = away;
            nearest = part;
        }
    }
    if (nearest != nullptr) {
        nearest->grabKeyboardFocus();
    }
}

} // namespace evenflow::app
