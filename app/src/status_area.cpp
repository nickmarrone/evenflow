// SPDX-License-Identifier: AGPL-3.0-or-later

#include "status_area.hpp"

#include <algorithm>
#include <cstddef>

namespace evenflow::app {

namespace {
constexpr int refreshes_per_second = 10;
}

StatusArea::StatusArea(engine::Engine& engine, StatusModel& model) : engine_(engine), model_(model)
{
    test_problem_.setTooltip("Has the engine post a test problem, to check this area");
    test_problem_.onClick = [this] { engine_.request_test_problem(); };
    addAndMakeVisible(test_problem_);
    startTimerHz(refreshes_per_second);
}

StatusArea::~StatusArea()
{
    stopTimer();
}

void StatusArea::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId).darker(0.3f));
    g.setFont(juce::FontOptions(14.0f));

    auto area = getLocalBounds().reduced(8, 4);
    area.removeFromRight(test_problem_.getWidth() + 8);
    if (model_.entries().empty()) {
        g.setColour(juce::Colours::grey);
        g.drawText(juce::String(model_.summary()), area.removeFromTop(row_height),
                   juce::Justification::centredLeft);
        return;
    }
    g.setColour(juce::Colours::orange);
    for (const auto& entry : model_.entries()) {
        auto text = juce::String(entry.message);
        if (entry.count > 1) {
            text << " (x" << entry.count << ")";
        }
        g.drawText(text, area.removeFromTop(row_height), juce::Justification::centredLeft);
    }
}

void StatusArea::resized()
{
    test_problem_.setBounds(getLocalBounds().removeFromRight(150).reduced(6, 4).removeFromTop(24));
}

void StatusArea::mouseDown(const juce::MouseEvent& event)
{
    const int row = (event.y - 4) / row_height;
    if (row >= 0 && static_cast<std::size_t>(row) < model_.entries().size()
        && event.x < test_problem_.getX()) {
        const auto& entry = model_.entries()[static_cast<std::size_t>(row)];
        const auto& act = entry.problem.kind == engine::ProblemKind::missing_media
                              ? on_media_clicked
                              : on_crash_clicked;
        const bool acts = entry.problem.kind == engine::ProblemKind::missing_media
                          || entry.problem.kind == engine::ProblemKind::sandbox_crash;
        if (acts && act && !event.mods.isPopupMenu()) {
            act();
            return;
        }
        // A right-click dismisses those messages too.
        model_.dismiss(entry.id);
        repaint();
    }
}

void StatusArea::timerCallback()
{
    if (model_.revision() != drawn_revision_) {
        drawn_revision_ = model_.revision();
        repaint();
    }
}

} // namespace evenflow::app
