// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_events/juce_events.h>

namespace evenflow::app {

// Sees to it that no key or click is left lying (Linux). JUCE waits for its connection to the
// X server to have something to read. While it draws it also asks Xlib whether the last
// picture has been shown (XCheckTypedWindowEvent), and that reads whatever has come, keeps it
// in Xlib's queue, and leaves nothing to wake up for: a key that came just then would wait
// until the server is next asked for something. This looks at the queue now and then, and asks.
class QueuedInput final : private juce::Timer {
public:
    QueuedInput();
    ~QueuedInput() override;
    QueuedInput(const QueuedInput&) = delete;
    QueuedInput& operator=(const QueuedInput&) = delete;
    QueuedInput(QueuedInput&&) = delete;
    QueuedInput& operator=(QueuedInput&&) = delete;

    // Whether anything lies there now.
    [[nodiscard]] static bool waits();

private:
    void timerCallback() override;
};

} // namespace evenflow::app
