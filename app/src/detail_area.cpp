// SPDX-License-Identifier: AGPL-3.0-or-later

#include "detail_area.hpp"

namespace evenflow::app {

namespace {
constexpr int refreshes_per_second = 30;
constexpr int buttons_height = 24;
constexpr int button_width = 80;
} // namespace

DetailArea::DetailArea(const GridModel& grid, ChainView& chain, ModulationView& modulation,
                       ClipView& clip)
    : grid_(grid), chain_(chain), modulation_(modulation), clip_(clip),
      selection_(grid.selection()), selections_(grid.selections())
{
    for (juce::TextButton* const button : {&chain_button_, &clip_button_}) {
        button->setClickingTogglesState(true);
        button->setRadioGroupId(1);
        addAndMakeVisible(*button);
    }
    chain_button_.setTitle("Show the chain");
    chain_button_.setTooltip("Shows the selected track's or Main's chain, and the LFOs");
    chain_button_.onClick = [this] { show_clip(false); };
    clip_button_.setTitle("Show the clip");
    clip_button_.setTooltip("Shows the selected clip");
    clip_button_.onClick = [this] { show_clip(true); };
    addChildComponent(chain_);
    addChildComponent(modulation_);
    addChildComponent(clip_);
    show_clip(selection_.kind == GridModel::Selection::Kind::clip);
    startTimerHz(refreshes_per_second);
}

DetailArea::~DetailArea()
{
    stopTimer();
}

void DetailArea::show_clip(bool shown)
{
    (shown ? clip_button_ : chain_button_).setToggleState(true, juce::dontSendNotification);
    clip_.setVisible(shown);
    chain_.setVisible(!shown);
    modulation_.setVisible(!shown);
}

void DetailArea::timerCallback()
{
    const GridModel::Selection selection = grid_.selection();
    const std::uint64_t selections = grid_.selections();
    if (selection == selection_ && selections == selections_) {
        return;
    }
    selection_ = selection;
    selections_ = selections;
    if (selection.kind == GridModel::Selection::Kind::clip) {
        show_clip(true);
    } else if (selection.kind == GridModel::Selection::Kind::track
               || selection.kind == GridModel::Selection::Kind::main) {
        show_clip(false);
    }
}

void DetailArea::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
}

void DetailArea::resized()
{
    auto area = getLocalBounds();
    auto buttons = area.removeFromTop(buttons_height).reduced(4, 1);
    chain_button_.setBounds(buttons.removeFromLeft(button_width));
    buttons.removeFromLeft(4);
    clip_button_.setBounds(buttons.removeFromLeft(button_width));
    clip_.setBounds(area);
    chain_.setBounds(area.removeFromTop(ChainView::preferred_height));
    modulation_.setBounds(area);
}

} // namespace evenflow::app
