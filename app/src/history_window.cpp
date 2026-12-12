// SPDX-License-Identifier: AGPL-3.0-or-later

#include "history_window.hpp"

#include <exception>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int row_height = 24;
constexpr int refresh_milliseconds = 250;
constexpr int problem_height = 22;

} // namespace

HistoryList::HistoryList(HistoryModel& model, std::function<void()> jumped)
    : model_(model), jumped_(std::move(jumped))
{
    // Space and the Undo keys go to the key mappings, whatever was clicked.
    list_.setWantsKeyboardFocus(false);
    list_.setMouseClickGrabsKeyboardFocus(false);
    list_.setRowHeight(row_height);
    addAndMakeVisible(list_);
    problem_.setJustificationType(juce::Justification::centredLeft);
    problem_.setColour(juce::Label::textColourId, juce::Colours::orange);
    addAndMakeVisible(problem_);
    setSize(preferred_width, preferred_height);
    refresh();
    startTimer(refresh_milliseconds);
}

HistoryList::~HistoryList() = default;

void HistoryList::resized()
{
    auto area = getLocalBounds();
    problem_.setBounds(area.removeFromBottom(problem_height));
    list_.setBounds(area);
}

int HistoryList::getNumRows()
{
    return static_cast<int>(model_.rows().size());
}

void HistoryList::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool)
{
    if (row < 0 || static_cast<std::size_t>(row) >= model_.rows().size()) {
        return;
    }
    const auto& entry = model_.rows()[static_cast<std::size_t>(row)];
    const auto text = findColour(juce::ListBox::textColourId);
    if (entry.current) {
        g.setColour(findColour(juce::TextEditor::highlightColourId));
        g.fillRect(0, 0, width, height);
    }
    // A step that has been taken back is dimmed: redo would do it again.
    g.setColour(entry.done ? text : text.withMultipliedAlpha(0.45f));
    g.setFont(juce::FontOptions(static_cast<float>(height) * 0.6f,
                                entry.current ? juce::Font::bold : juce::Font::plain));
    const auto name = juce::String(entry.name);
    constexpr int pad = 8;
    constexpr int tag_width = 56;
    g.drawText(name, pad, 0, width - 2 * pad - tag_width, height, juce::Justification::centredLeft, true);
    if (entry.saved) {
        g.setColour(text.withMultipliedAlpha(0.7f));
        g.setFont(juce::FontOptions(static_cast<float>(height) * 0.5f));
        g.drawText("saved", width - pad - tag_width, 0, tag_width, height, juce::Justification::centredRight);
    }
}

void HistoryList::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    if (row < 0 || static_cast<std::size_t>(row) >= model_.rows().size()) {
        return;
    }
    // A mouse callback: nothing may escape into JUCE (jump_to does not throw).
    problem_.setText(model_.jump_to(model_.rows()[static_cast<std::size_t>(row)].position),
                     juce::dontSendNotification);
    refresh();
    try {
        if (jumped_) {
            jumped_();
        }
    } catch (const std::exception& problem) {
        juce::Logger::writeToLog(juce::String("History: ") + problem.what());
    }
}

void HistoryList::timerCallback()
{
    refresh();
}

void HistoryList::refresh()
{
    if (!model_.refresh()) {
        return;
    }
    list_.updateContent();
    list_.repaint();
    for (const auto& entry : model_.rows()) {
        if (entry.current) {
            list_.scrollToEnsureRowIsOnscreen(static_cast<int>(entry.position));
            break;
        }
    }
}

HistoryWindow::HistoryWindow(HistoryModel& model, juce::KeyListener* keys, std::function<void()> jumped)
    : DocumentWindow("History",
                     juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                         juce::ResizableWindow::backgroundColourId),
                     DocumentWindow::closeButton)
{
    setContentOwned(new HistoryList(model, std::move(jumped)), true);
    setUsingNativeTitleBar(true);
    setResizable(true, false);
    if (keys != nullptr) {
        addKeyListener(keys);
    }
    centreWithSize(getWidth(), getHeight());
    setVisible(true);
}

} // namespace evenflow::app
