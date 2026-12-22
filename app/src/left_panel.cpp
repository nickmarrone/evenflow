// SPDX-License-Identifier: AGPL-3.0-or-later

#include "left_panel.hpp"

#include "parts.hpp"

#include <evenflow/app/look.hpp>

namespace evenflow::app {

namespace {
constexpr int refreshes_per_second = 10;
constexpr int header_height = 38;
constexpr int row_pitch = 28;
constexpr int fold_size = 26;
} // namespace

LeftPanel::LeftPanel(ModulationModel& model) : model_(model)
{
    fold_.setMouseClickGrabsKeyboardFocus(false);
    fold_.onClick = [this] {
        if (on_fold) {
            on_fold();
        }
    };
    addAndMakeVisible(fold_);
    viewport_.setViewedComponent(&list_, false);
    viewport_.setScrollBarsShown(true, false);
    addChildComponent(viewport_);
    show_open(false);
    sync();
    startTimerHz(refreshes_per_second);
}

LeftPanel::~LeftPanel()
{
    stopTimer();
}

void LeftPanel::show_open(bool open)
{
    open_ = open;
    fold_.show("left panel", !open);
    viewport_.setVisible(open);
    resized();
    repaint();
}

void LeftPanel::timerCallback()
{
    sync();
}

void LeftPanel::sync()
{
    const ModulationModel::View view = model_.view();
    std::vector<Row> rows;
    const auto add = [&rows](const auto& modulators) {
        for (const auto& modulator : modulators) {
            rows.push_back({modulator.id, juce::String::fromUTF8(modulator.name.c_str())});
        }
    };
    add(view.lfos);
    add(view.envelopes);
    add(view.sequencers);
    add(view.followers);
    add(view.randoms);
    if (rows != rows_) {
        rows_ = std::move(rows);
        buttons_.clear();
        for (const Row& row : rows_) {
            auto button = std::make_unique<juce::TextButton>(row.name);
            button->setMouseClickGrabsKeyboardFocus(false);
            button->onClick = [this, id = row.id] { model_.select(id); };
            list_.addAndMakeVisible(*button);
            buttons_.push_back(std::move(button));
        }
        resized();
        repaint();
    }
    for (std::size_t row = 0; row < rows_.size(); ++row) {
        buttons_[row]->setToggleState(view.selected == engine::ModulationSource{rows_[row].id},
                                      juce::dontSendNotification);
    }
}

void LeftPanel::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
    g.setColour(parts::to_juce(look::line));
    g.fillRect(getLocalBounds().removeFromRight(1));
    if (!open_) {
        return;
    }
    auto area = getLocalBounds().reduced(10, 0);
    g.setColour(parts::to_juce(look::ink));
    g.setFont(parts::font(14.0F, parts::Weight::semi_bold));
    g.drawText("Sources", area.removeFromTop(header_height), juce::Justification::centredLeft);
    if (rows_.empty()) {
        g.setColour(parts::to_juce(look::muted));
        g.setFont(parts::font(look::usual_text));
        g.drawText("No Modulators yet", area.removeFromTop(row_pitch),
                   juce::Justification::centredLeft);
    }
}

void LeftPanel::resized()
{
    auto area = getLocalBounds();
    auto header = area.removeFromTop(header_height).reduced(6, 6);
    fold_.setBounds(header.removeFromRight(fold_size).withHeight(fold_size));
    viewport_.setBounds(area.withTrimmedLeft(8).withTrimmedRight(4));
    const int width = viewport_.getWidth() - viewport_.getScrollBarThickness();
    list_.setSize(juce::jmax(0, width), static_cast<int>(buttons_.size()) * row_pitch);
    for (std::size_t row = 0; row < buttons_.size(); ++row) {
        buttons_[row]->setBounds(0, static_cast<int>(row) * row_pitch, list_.getWidth(),
                                 row_pitch - 2);
    }
}

} // namespace evenflow::app
