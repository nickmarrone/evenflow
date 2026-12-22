// SPDX-License-Identifier: AGPL-3.0-or-later

#include "detail_area.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

namespace evenflow::app {

namespace {
constexpr int refreshes_per_second = 30;
constexpr int buttons_height = 24;
constexpr int button_width = 80;
} // namespace

DetailArea::DetailArea(const GridModel& grid, ChainView& chain, ModulationView& modulation,
                       ClipView& clip, SceneView& scene)
    : grid_(grid), chain_(chain), modulation_(modulation), clip_(clip), scene_(scene),
      selection_(grid.selection()), selections_(grid.selections())
{
    for (TabButton* const button : {&chain_button_, &clip_button_, &scene_button_}) {
        button->setClickingTogglesState(true);
        button->setRadioGroupId(1);
        addAndMakeVisible(*button);
    }
    chain_button_.setTitle("Show the chain");
    chain_button_.setTooltip("Shows the selected track's or Main's chain, and the LFOs");
    chain_button_.onClick = [this] { show(Shown::chain); };
    clip_button_.setTitle("Show the clip");
    clip_button_.setTooltip("Shows the selected clip");
    clip_button_.onClick = [this] { show(Shown::clip); };
    scene_button_.setTitle("Show the Scene");
    scene_button_.setTooltip("Shows the tempo and the time signature that the selected Scene sets");
    scene_button_.onClick = [this] { show(Shown::scene); };
    addChildComponent(chain_);
    addChildComponent(modulation_);
    addChildComponent(clip_);
    addChildComponent(scene_);
    show(selection_.kind == GridModel::Selection::Kind::clip    ? Shown::clip
         : selection_.kind == GridModel::Selection::Kind::scene ? Shown::scene
                                                                : Shown::chain);
    startTimerHz(refreshes_per_second);
}

DetailArea::~DetailArea()
{
    stopTimer();
}

void DetailArea::show(Shown shown)
{
    (shown == Shown::clip    ? clip_button_
     : shown == Shown::scene ? scene_button_
                             : chain_button_)
        .setToggleState(true, juce::dontSendNotification);
    clip_.setVisible(shown == Shown::clip);
    scene_.setVisible(shown == Shown::scene);
    chain_.setVisible(shown == Shown::chain);
    modulation_.setVisible(shown == Shown::chain);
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
        show(Shown::clip);
    } else if (selection.kind == GridModel::Selection::Kind::scene) {
        show(Shown::scene);
    } else if (selection.kind == GridModel::Selection::Kind::track
               || selection.kind == GridModel::Selection::Kind::main) {
        show(Shown::chain);
    }
}

void DetailArea::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
}

void DetailArea::resized()
{
    auto area = getLocalBounds();
    auto buttons = area.removeFromTop(buttons_height).reduced(4, 1);
    chain_button_.setBounds(buttons.removeFromLeft(button_width));
    buttons.removeFromLeft(4);
    clip_button_.setBounds(buttons.removeFromLeft(button_width));
    buttons.removeFromLeft(4);
    scene_button_.setBounds(buttons.removeFromLeft(button_width));
    clip_.setBounds(area);
    scene_.setBounds(area);
    chain_.setBounds(area.removeFromTop(ChainView::preferred_height));
    modulation_.setBounds(area);
}

} // namespace evenflow::app
