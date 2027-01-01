// SPDX-License-Identifier: AGPL-3.0-or-later

#include "history_window.hpp"
#include "one_off.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include "keyboard_focus.hpp"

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
    list_.setMouseClickGrabsKeyboardFocus(false);
    list_.setTitle("Steps"); // the arrows choose one, and Return goes to it
    list_.setRowHeight(row_height);
    addAndMakeVisible(list_);
    problem_.setJustificationType(juce::Justification::centredLeft);
    problem_.setColour(juce::Label::textColourId, parts::to_juce(look::warning));
    problem_.setTitle("Note");
    addAndMakeVisible(problem_);
    setSize(preferred_width, preferred_height);
    refresh();
    startTimer(refresh_milliseconds);
    set_refresh_ms(*this, refresh_milliseconds);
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
    const auto text = parts::to_juce(entry.current ? look::ink_on_light
                                     : entry.done  ? look::ink
                                                   : look::muted);
    if (entry.current) {
        g.setColour(parts::to_juce(look::ink));
        g.fillRect(0, 0, width, height);
    }
    // A step that has been taken back is dimmed: redo would do it again.
    g.setColour(text);
    g.setFont(parts::font(look::usual_text,
                          entry.current ? parts::Weight::semi_bold : parts::Weight::regular));
    const auto name = juce::String(entry.name);
    constexpr int pad = 8;
    constexpr int tag_width = 56;
    g.drawText(name, pad, 0, width - 2 * pad - tag_width, height, juce::Justification::centredLeft, true);
    if (entry.saved) {
        g.setFont(parts::font(look::smallest_text));
        g.drawText("saved", width - pad - tag_width, 0, tag_width, height, juce::Justification::centredRight);
    }
}

juce::String HistoryList::getNameForRow(int row)
{
    if (row < 0 || static_cast<std::size_t>(row) >= model_.rows().size()) {
        return {};
    }
    const auto& entry = model_.rows()[static_cast<std::size_t>(row)];
    return juce::String(entry.name) + (entry.current ? ", current" : "")
           + (entry.done ? "" : ", undone") + (entry.saved ? ", saved" : "");
}

void HistoryList::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    go_to(row);
}

void HistoryList::go_to(int row)
{
    if (row < 0 || static_cast<std::size_t>(row) >= model_.rows().size()) {
        return;
    }
    // A callback: nothing may escape into JUCE (jump_to does not throw).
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

} // namespace evenflow::app
