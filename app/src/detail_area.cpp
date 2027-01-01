// SPDX-License-Identifier: AGPL-3.0-or-later

#include "detail_area.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {
constexpr int refreshes_per_second = 30;
constexpr int buttons_height = DetailArea::tabs_height;
constexpr int button_width = 66;
constexpr int perform_button_width = 80;
constexpr int mappings_button_width = 84;
constexpr int head_width = 200; // the name of what is shown
constexpr int handle_width = 34; // what the area is dragged by
constexpr int tools_least = 200; // the chain's buttons
} // namespace

DetailArea::DetailArea(const GridModel& grid, ChainView& chain, CvView& cv,
                       ModulationView& modulation,
                       ClipView& clip, SceneView& scene,
                       PerformView& perform, ModulationModel& sources,
                       ControllerMapView& mappings, ControllerMapModel& controllers)
    : grid_(grid), chain_(chain), cv_(cv), modulation_(modulation), clip_(clip), scene_(scene),
      perform_(perform),
      sources_(sources), mappings_(mappings), controllers_(controllers), selection_(grid.selection()),
      clip_picked_(grid.selected_clip()), selections_(grid.selections()),
      source_selections_(sources.selections())
{
    for (TabButton* const button : {&chain_button_, &clip_button_, &scene_button_, &source_button_,
          &controls_button_, &devices_button_, &mappings_button_}) {
        // Not a radio group: JUCE clicks the button it turns off, which would show its tab.
        button->setToggleable(true);
        button->setClickingTogglesState(false);
        addChildComponent(*button);
    }
    chain_button_.setTitle("Show the chain");
    chain_button_.setTooltip("Shows the selected track's or Main's chain");
    chain_button_.onClick = [this] { pick(Shown::chain); };
    clip_button_.setTitle("Show the clip");
    clip_button_.setTooltip("Shows the selected clip");
    clip_button_.onClick = [this] { pick(Shown::clip); };
    scene_button_.setTitle("Show the Scene");
    scene_button_.setTooltip("Shows the tempo and the time signature that the selected Scene sets");
    scene_button_.onClick = [this] { pick(Shown::scene); };
    source_button_.setTitle("Show the CV");
    source_button_.setTooltip("Shows the CV modules of the selected track or the Project, and their cables");
    // Back where the user was in it; once more, all modules.
    source_button_.onClick = [this] { pick(shown_ == cv_shown_ ? Shown::modules : cv_shown_); };
    modules_button_.setTooltip("Shows all the CV modules and their cables again");
    modules_button_.onClick = [this] { pick(Shown::modules); };
    addChildComponent(modules_button_);
    controls_button_.setTitle("Show the controls");
    controls_button_.setTooltip("Shows the controls chosen for the selected track");
    controls_button_.onClick = [this] { pick(Shown::controls); };
    devices_button_.setTitle("Show the Devices");
    devices_button_.setTooltip("Shows the switches of the selected track's Devices");
    devices_button_.onClick = [this] { pick(Shown::devices); };
    mappings_button_.setTitle("Show the mappings");
    mappings_button_.setTooltip("Shows what the controllers move");
    mappings_button_.onClick = [this] { pick(Shown::mappings); };
    fill_.setTitle("Fill the window");
    fill_.setTooltip("Makes the lower area fill the window, or brings the Grid back");
    fill_.onClick = [this] {
        if (on_fill) {
            on_fill();
        }
    };
    addAndMakeVisible(fill_);
    cancel_mapping_.setTitle("Cancel mapping");
    cancel_mapping_.setTooltip("Stops waiting for what the CV is to move (Esc)");
    cancel_mapping_.setMouseClickGrabsKeyboardFocus(false);
    cancel_mapping_.onClick = [this] {
        sources_.cancel_mapping();
        follow();
    };
    addChildComponent(cancel_mapping_);
    release_all_.setTitle("Release all");
    release_all_.setTooltip("Gives every control taken over by hand back to its Range mapping or its automation");
    release_all_.setMouseClickGrabsKeyboardFocus(false);
    release_all_.onClick = [this] {
        sources_.release_all();
        follow();
    };
    addChildComponent(release_all_);
    addAndMakeVisible(edge_);
    addChildComponent(chain_);
    addChildComponent(chain_.head());
    addChildComponent(chain_.tools());
    addChildComponent(cv_);
    addChildComponent(cv_.head());
    addChildComponent(cv_.tools());
    addChildComponent(modulation_);
    addChildComponent(modulation_.head());
    addChildComponent(modulation_.tools());
    addChildComponent(clip_);
    addChildComponent(clip_.head());
    addChildComponent(scene_);
    addChildComponent(scene_.head());
    addChildComponent(mappings_);
    addChildComponent(mappings_.head());
    addChildComponent(perform_);
    addChildComponent(perform_.head());
    addChildComponent(perform_.tools());
    show(selection_.kind == GridModel::Selection::Kind::clip    ? Shown::clip
         : selection_.kind == GridModel::Selection::Kind::scene ? Shown::scene
                                                                : Shown::chain);
    startTimerHz(refreshes_per_second);
}

DetailArea::~DetailArea()
{
    stopTimer();
}

void DetailArea::show_layout(WindowLayout layout)
{
    if (layout != layout_) {
        layout_ = layout;
        if (shown_ == Shown::mappings) {
            std::swap(in_other_, before_mappings_);
            show(Shown::mappings);
        } else {
            show(std::exchange(in_other_, shown_));
        }
        resized();
    }
}

void DetailArea::show(Shown shown)
{
    shown_ = shown;
    if (shown == Shown::modules || shown == Shown::source) {
        cv_shown_ = shown;
    }
    for (TabButton* const button : {&chain_button_, &clip_button_, &scene_button_, &source_button_}) {
        button->setVisible(!in_perform());
    }
    controls_button_.setVisible(in_perform());
    devices_button_.setVisible(in_perform());
    const auto light = [shown](juce::Button& button, Shown tab) {
        button.setToggleState(shown == tab, juce::dontSendNotification);
    };
    light(chain_button_, Shown::chain);
    light(clip_button_, Shown::clip);
    light(scene_button_, Shown::scene);
    light(source_button_, shown == Shown::modules ? Shown::modules : Shown::source);
    modules_button_.setVisible(shown == Shown::source);
    cv_.setVisible(shown == Shown::modules);
    cv_.head().setVisible(shown == Shown::modules);
    cv_.tools().setVisible(shown == Shown::modules);
    light(controls_button_, Shown::controls);
    light(mappings_button_, Shown::mappings);
    mappings_.setVisible(shown == Shown::mappings);
    mappings_.head().setVisible(shown == Shown::mappings);
    light(devices_button_, Shown::devices);
    if (in_perform()) {
        perform_.show(shown == Shown::devices ? PerformView::Shown::devices
                                              : PerformView::Shown::controls);
    }
    name_fill();
    const bool performs = in_perform() && shown != Shown::mappings;
    perform_.setVisible(performs);
    perform_.head().setVisible(performs);
    perform_.tools().setVisible(performs);
    clip_.setVisible(shown == Shown::clip);
    clip_.head().setVisible(shown == Shown::clip);
    scene_.setVisible(shown == Shown::scene);
    scene_.head().setVisible(shown == Shown::scene);
    chain_.setVisible(shown == Shown::chain);
    chain_.head().setVisible(shown == Shown::chain);
    chain_.tools().setVisible(shown == Shown::chain);
    modulation_.setVisible(shown == Shown::source);
    modulation_.head().setVisible(shown == Shown::source);
    modulation_.tools().setVisible(shown == Shown::source);
}

void DetailArea::pick(Shown shown)
{
    // What was selected just before the click does not take the tab back.
    follow();
    show(shown);
}

void DetailArea::timerCallback()
{
    follow();
}

void DetailArea::follow()
{
    if (const bool maps = controllers_.on(); mappings_button_.isVisible() != maps) {
        mappings_button_.setVisible(maps);
        if (maps) {
            before_mappings_ = shown_;
            show(Shown::mappings);
        } else if (shown_ == Shown::mappings) {
            show(before_mappings_);
        }
        resized();
    }
    const auto waiting = sources_.waiting();
    if (waiting && !cancel_mapping_.isVisible()) {
        maps_from_modules_ = shown_ == Shown::modules;
    }
    if (waiting) {
        cancel_mapping_.setButtonText("Cancel mapping " + juce::String(sources_.tag_of(*waiting)));
    }
    if (cancel_mapping_.isVisible() != waiting.has_value()) {
        cancel_mapping_.setVisible(waiting.has_value());
        resized();
    }
    if (const bool holds = sources_.holds_any(); release_all_.isVisible() != holds) {
        release_all_.setVisible(holds);
        resized();
    }
    if (const std::uint64_t picked = sources_.selections(); picked != source_selections_) {
        source_selections_ = picked;
        // A mapping that began among the strips ends there, and so does what has no other view.
        const auto selected = sources_.view().selected;
        const bool among_strips =
            maps_from_modules_ || (selected && !sources_.has_own_view(*selected));
        // Nothing is, if what was selected went again before this looked.
        if (among_strips || selected) {
            show_picked(among_strips ? Shown::modules : Shown::source);
        }
    }
    maps_from_modules_ = waiting && maps_from_modules_;
    const GridModel::Selection selection = grid_.selection();
    const std::uint64_t selections = grid_.selections();
    const auto clip = grid_.selected_clip();
    const bool other_clip = clip && clip != clip_picked_;
    clip_picked_ = clip;
    if (selection == selection_ && selections == selections_ && !other_clip) {
        return;
    }
    selection_ = selection;
    selections_ = selections;
    if (clip) {
        show_picked(Shown::clip);
    } else if (selection.kind == GridModel::Selection::Kind::track
               || selection.kind == GridModel::Selection::Kind::main) {
        show_picked(Shown::chain);
    }
}

void DetailArea::show_picked(Shown shown)
{
    if (shown_ == Shown::mappings) { // a click picks what is to be mapped
        (in_perform() ? in_other_ : before_mappings_) = shown;
        return;
    }
    if (in_perform()) {
        in_other_ = shown; // for when Build is back
    } else {
        show(shown);
    }
}

void DetailArea::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
}

void DetailArea::resized()
{
    auto area = getLocalBounds();
    auto buttons = area.removeFromTop(buttons_height).reduced(6, 4);
    const auto head = buttons.removeFromLeft(head_width);
    chain_.head().setBounds(head);
    clip_.head().setBounds(head);
    scene_.head().setBounds(head);
    modulation_.head().setBounds(head);
    cv_.head().setBounds(head);
    perform_.head().setBounds(head);
    mappings_.head().setBounds(head);
    if (in_perform()) {
        auto tabs = buttons;
        controls_button_.setBounds(tabs.removeFromLeft(perform_button_width));
        tabs.removeFromLeft(4);
        devices_button_.setBounds(tabs.removeFromLeft(perform_button_width));
        tabs.removeFromLeft(4);
        mappings_button_.setBounds(tabs.removeFromLeft(mappings_button_width));
    }
    chain_button_.setBounds(buttons.removeFromLeft(button_width));
    buttons.removeFromLeft(4);
    clip_button_.setBounds(buttons.removeFromLeft(button_width));
    buttons.removeFromLeft(4);
    scene_button_.setBounds(buttons.removeFromLeft(button_width));
    buttons.removeFromLeft(4);
    source_button_.setBounds(buttons.removeFromLeft(button_width));
    if (mappings_button_.isVisible() && !in_perform()) {
        buttons.removeFromLeft(4);
        mappings_button_.setBounds(buttons.removeFromLeft(mappings_button_width));
    }
    fill_.setBounds(buttons.removeFromRight(button_width));
    buttons.removeFromRight(handle_width);
    buttons.removeFromLeft(12);
    if (release_all_.isVisible()) {
        release_all_.setBounds(buttons.removeFromRight(82));
        buttons.removeFromRight(6);
    }
    if (cancel_mapping_.isVisible()) {
        cancel_mapping_.setBounds(buttons.removeFromRight(130));
        buttons.removeFromRight(6);
    }
    // Patch view's labels leave the tools their buttons.
    labels_ = buttons.removeFromLeft(std::clamp(buttons.getWidth() - tools_least, 0, labels_wanted_));
    chain_.tools().setBounds(buttons);
    perform_.tools().setBounds(buttons);
    cv_.tools().setBounds(buttons);
    modulation_.tools().setBounds(buttons.removeFromRight(82));
    modules_button_.setBounds(buttons.removeFromLeft(90));
    edge_.setBounds(getLocalBounds().removeFromTop(buttons_height));
    edge_.toBack();
    clip_.setBounds(area);
    scene_.setBounds(area);
    chain_.setBounds(area);
    modulation_.setBounds(area);
    cv_.setBounds(area);
    perform_.setBounds(area);
    mappings_.setBounds(area);
}

juce::Rectangle<int> DetailArea::label_room(int wanted)
{
    if (wanted != labels_wanted_) {
        labels_wanted_ = wanted;
        resized();
    }
    return labels_;
}

void DetailArea::show_filled(bool filled)
{
    fill_.setToggleState(filled, juce::dontSendNotification);
    name_fill();
    edge_.setVisible(!filled);
}

// Among the modules it says what it is there for (TOOL-69).
void DetailArea::name_fill()
{
    fill_.setButtonText(shown_ != Shown::modules ? "Fill"
                        : fill_.getToggleState() ? "Shrink"
                                                 : "Expand");
}

DetailArea::Edge::Edge(DetailArea& area) : area_(area)
{
    setTitle("Height of the lower area");
    setWantsKeyboardFocus(true);
    setMouseClickGrabsKeyboardFocus(false);
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
}

void DetailArea::Edge::paint(juce::Graphics& g)
{
    g.setColour(parts::to_juce(look::edge));
    const auto lines = getLocalBounds()
                           .withTrimmedRight(button_width + 16)
                           .removeFromRight(20)
                           .withSizeKeepingCentre(20, 10);
    for (int line = 0; line < 3; ++line) {
        g.fillRect(lines.getX(), lines.getY() + line * 4, lines.getWidth(), 1);
    }
}

void DetailArea::Edge::mouseDown(const juce::MouseEvent& event)
{
    height_ = area_.getHeight();
    from_ = event.getScreenY();
}

void DetailArea::Edge::mouseDrag(const juce::MouseEvent& event)
{
    if (area_.on_height_dragged) {
        // On the screen, since the edge moves with the area.
        area_.on_height_dragged(height_ + from_ - event.getScreenY());
    }
}

bool DetailArea::Edge::keyPressed(const juce::KeyPress& key)
{
    constexpr int step = 10;
    if ((key != juce::KeyPress::upKey && key != juce::KeyPress::downKey) || !area_.on_height_dragged) {
        return false;
    }
    area_.on_height_dragged(area_.getHeight() + (key == juce::KeyPress::upKey ? step : -step));
    return true;
}

} // namespace evenflow::app
