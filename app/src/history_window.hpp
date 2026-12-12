// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/history_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace evenflow::app {

// The history list (PRJ-32): the steps of the undo history, oldest first, the
// current one marked, the steps taken back dimmed, and the one the Project was
// saved at tagged. A click on a row jumps to it. It only draws what
// HistoryModel holds and forwards the click; it looks at the model a few times
// a second, so it follows the Edit menu's Undo and Redo, an edit, and a Project
// being opened.
class HistoryList final : public juce::Component, private juce::ListBoxModel, private juce::Timer {
public:
    // `jumped` is called after every jump, so the app can refresh what depends
    // on the history (the Undo and Redo items of the Edit menu).
    HistoryList(HistoryModel& model, std::function<void()> jumped);
    ~HistoryList() override;

    HistoryList(const HistoryList&) = delete;
    HistoryList& operator=(const HistoryList&) = delete;
    HistoryList(HistoryList&&) = delete;
    HistoryList& operator=(HistoryList&&) = delete;

    void resized() override;

    static constexpr int preferred_width = 320;
    static constexpr int preferred_height = 420;

private:
    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;
    void timerCallback() override;
    // Looks at the model again; draws and scrolls to the current row if it changed.
    void refresh();

    HistoryModel& model_;
    std::function<void()> jumped_;
    juce::ListBox list_{"History", this};
    juce::Label problem_;
};

// A window of its own for the list, not a dialog: it does not block the main
// window or playback. Closing it only hides it. Keys the window does not use
// go to `keys`, so Space still plays and stops, and Undo and Redo still work,
// from here.
class HistoryWindow final : public juce::DocumentWindow {
public:
    HistoryWindow(HistoryModel& model, juce::KeyListener* keys, std::function<void()> jumped);

    void closeButtonPressed() override { setVisible(false); }
};

} // namespace evenflow::app
