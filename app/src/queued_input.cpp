// SPDX-License-Identifier: AGPL-3.0-or-later

// JUCE then includes the headers of X too, which have to come before all else of it.
#define JUCE_GUI_BASICS_INCLUDE_XHEADERS 1
#include <juce_gui_basics/juce_gui_basics.h>

#include "queued_input.hpp"

namespace evenflow::app {

namespace {

// Too short to be felt, and seldom enough to cost nothing.
constexpr int look_every_ms = 30;

} // namespace

QueuedInput::QueuedInput()
{
    startTimer(look_every_ms);
}

QueuedInput::~QueuedInput()
{
    stopTimer();
}

bool QueuedInput::waits()
{
    auto* const display = juce::XWindowSystem::getInstance()->getDisplay();
    return display != nullptr
           && juce::X11Symbols::getInstance()->xEventsQueued(display, QueuedAlready) > 0;
}

void QueuedInput::timerCallback()
{
    if (waits()) {
        // After any request JUCE looks at the queue itself, and has it handled.
        juce::X11Symbols::getInstance()->xSync(juce::XWindowSystem::getInstance()->getDisplay(),
                                               False);
    }
}

} // namespace evenflow::app
