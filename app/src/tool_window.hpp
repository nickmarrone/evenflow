// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "typing.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <utility>

namespace evenflow::app {

// A window of its own for one Page: a settings page, the history, a plugin's
// parameters. It stays above the window of `over` but is not a dialog: it does
// not block the main window or playback. Closing it only hides it, and
// bring_forward() shows it, the first time too.
// Keys the window does not use go to `keys`, so Space still plays and stops,
// and Undo and Redo still work, from here.
template <class Page>
class ToolWindow final : public juce::DocumentWindow {
public:
    // The Page sets its own size when it is made from `arguments`.
    template <class... Arguments>
    ToolWindow(const juce::String& title, juce::Component& over, juce::KeyListener& keys,
               Arguments&&... arguments)
        : DocumentWindow(title,
                         juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                             juce::ResizableWindow::backgroundColourId),
                         DocumentWindow::closeButton, false)
    {
        auto page = std::make_unique<Page>(std::forward<Arguments>(arguments)...);
        page_ = page.get();
        setContentOwned(page.release(), true);
        setUsingNativeTitleBar(true);
        setResizable(true, false);
        addKeyListener(&keys);
        setAssociatedComponent(&over);
        addToDesktop();
        centreWithSize(getWidth(), getHeight());
    }

    [[nodiscard]] Page& page() noexcept { return *page_; }

    void bring_forward()
    {
        setVisible(true);
        toFront(true);
    }

    // Called when the user closes the window, before it is hidden.
    std::function<void()> on_closed;
    // Whether the user can close it now; without it, always.
    std::function<bool()> may_close;

    void closeButtonPressed() override
    {
        finish_typing();
        if (may_close && !may_close()) {
            return;
        }
        if (on_closed) {
            on_closed();
        }
        setVisible(false);
    }

    // The keyboard comes here first: the page has it, if it uses keys itself.
    void focusGained(FocusChangeType cause) override
    {
        if (page_ != nullptr && page_->getWantsKeyboardFocus()) {
            page_->grabKeyboardFocus();
        } else {
            DocumentWindow::focusGained(cause);
        }
    }

private:
    Page* page_ = nullptr; // the window's content, which it owns
};

} // namespace evenflow::app
