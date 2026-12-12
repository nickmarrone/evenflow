// SPDX-License-Identifier: AGPL-3.0-or-later

#include "modulation_view.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 10;
constexpr int row_height = 22;
constexpr int row_gap = 2;
constexpr int title_height = 22;
constexpr int lfo_width = 400;
constexpr int text_box_width = 64;
constexpr int scroll_bar_width = 8;

void keep_focus_away(juce::Button& button)
{
    // Space plays and stops the Transport even after a click on these.
    button.setMouseClickGrabsKeyboardFocus(false);
}

} // namespace

ModulationView::LfoRow::LfoRow() : rate(ModulationModel::rate_control())
{
    rate.setSliderStyle(juce::Slider::LinearHorizontal);
    rate.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
    rate.setSkewFactorFromMidPoint(2.0);
    rate.setTooltip("Rate (double-click to reset to 1 Hz)");
    name.setClickingTogglesState(false);
    name.setTooltip("Shows this LFO's mappings");
    map.setTooltip("Then click a volume in the mixer, or a CV level, to modulate it");
    remove.setTooltip("Removes this LFO and its mappings");
    for (auto* button : {&name, &map, &remove}) {
        keep_focus_away(*button);
    }
}

ModulationView::AmountRow::AmountRow() : strength(ModulationModel::strength_control())
{
    strength.setSliderStyle(juce::Slider::LinearHorizontal);
    strength.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
    strength.setTooltip("Strength: how far the LFO moves it (double-click to reset)");
    remove.setTooltip("Removes this mapping");
    keep_focus_away(remove);
}

ModulationView::ModulationView(ModulationModel& model) : model_(model)
{
    title_.setText("Modulation", juce::dontSendNotification);
    add_project_lfo_.setTooltip("Adds a sine LFO to the Project, whichever track is selected");
    add_project_lfo_.onClick = [this] { done(model_.add_lfo(view_.project)); };
    add_track_lfo_.setTooltip("Adds a sine LFO to the selected track");
    add_track_lfo_.onClick = [this] {
        if (view_.track) {
            done(model_.add_lfo(*view_.track));
        }
    };
    cancel_.setTooltip("Stops mapping");
    cancel_.onClick = [this] {
        model_.cancel_mapping();
        triggerAsyncUpdate();
    };
    for (auto* button : {&add_project_lfo_, &add_track_lfo_, &cancel_}) {
        keep_focus_away(*button);
    }
    addAndMakeVisible(title_);
    addAndMakeVisible(add_project_lfo_);
    addAndMakeVisible(add_track_lfo_);
    addAndMakeVisible(panel_title_);
    addChildComponent(cancel_);
    for (auto [view, list] : {std::pair{&lfo_view_, &lfo_list_},
                              std::pair{&amount_view_, &amount_list_}}) {
        view->setViewedComponent(list, false);
        view->setScrollBarsShown(true, false);
        view->setScrollBarThickness(scroll_bar_width);
        addAndMakeVisible(view);
    }
    refresh();
    startTimerHz(refreshes_per_second);
}

ModulationView::~ModulationView()
{
    stopTimer();
    cancelPendingUpdate();
}

void ModulationView::timerCallback()
{
    refresh();
}

void ModulationView::handleAsyncUpdate()
{
    refresh();
}

void ModulationView::done(std::string message)
{
    message_ = std::move(message);
    resized(); // the lists make room for it
    repaint();
    // The rows follow once the click that made the edit is over: an edit can
    // remove the row the click was on.
    triggerAsyncUpdate();
}

void ModulationView::refresh()
{
    ModulationModel::View view = model_.view();
    if ((view.project != view_.project || view.track != view_.track) && !message_.empty()) {
        message_.clear(); // what was said was about another track
        resized();
        repaint();
    }
    view_ = std::move(view);
    std::string structure = std::to_string(view_.project.project);
    for (const auto& lfo : view_.lfos) {
        structure += ",l" + std::to_string(static_cast<std::uint64_t>(lfo.id));
    }
    if (view_.selected) {
        structure += ",s" + std::to_string(static_cast<std::uint64_t>(*view_.selected));
    }
    for (const auto& amount : view_.amounts) {
        structure += ",a" + std::to_string(static_cast<std::uint64_t>(amount.id));
    }
    if (structure != structure_) {
        structure_ = std::move(structure);
        rebuild();
    }
    show_values();
}

void ModulationView::rebuild()
{
    lfos_.clear();
    amounts_.clear();
    for (const auto& lfo : view_.lfos) {
        auto row = std::make_unique<LfoRow>();
        row->id = lfo.id;
        const engine::ModulatorId id = lfo.id;
        LfoRow& r = *row;
        row->name.onClick = [this, id] {
            model_.select(id);
            triggerAsyncUpdate();
        };
        const ModulationModel::Target target = lfo.target;
        row->rate.onValueChange = [this, target, id, &r] {
            done(model_.set_lfo_rate(target, id, r.rate.getValue(), r.rate.gesture()));
        };
        row->map.onClick = [this, id] {
            if (view_.mapping == id) {
                model_.cancel_mapping();
            } else {
                model_.start_mapping(id);
            }
            triggerAsyncUpdate();
        };
        row->remove.onClick = [this, target, id] { done(model_.remove_lfo(target, id)); };
        lfo_list_.addAndMakeVisible(row->name);
        lfo_list_.addAndMakeVisible(row->rate);
        lfo_list_.addAndMakeVisible(row->map);
        lfo_list_.addAndMakeVisible(row->remove);
        lfos_.push_back(std::move(row));
    }
    for (const auto& amount : view_.amounts) {
        auto row = std::make_unique<AmountRow>();
        row->id = amount.id;
        const engine::AmountId id = amount.id;
        AmountRow& r = *row;
        row->strength.onValueChange = [this, id, &r] {
            done(model_.set_strength(id, ModulationModel::strength_from_control(r.strength.getValue()),
                                     r.strength.gesture()));
        };
        row->remove.onClick = [this, id] { done(model_.remove_amount(id)); };
        amount_list_.addAndMakeVisible(row->destination);
        amount_list_.addAndMakeVisible(row->strength);
        amount_list_.addAndMakeVisible(row->curve);
        amount_list_.addAndMakeVisible(row->mode);
        amount_list_.addAndMakeVisible(row->remove);
        amounts_.push_back(std::move(row));
    }
    resized();
    repaint();
    // A newly selected LFO, such as one just added, comes into view.
    if (view_.selected != revealed_) {
        revealed_ = view_.selected;
        for (std::size_t n = 0; n < lfos_.size(); ++n) {
            if (lfos_[n]->id == revealed_) {
                const int top = static_cast<int>(n) * (row_height + row_gap);
                const int bottom = top + row_height + row_gap;
                const int seen = lfo_view_.getViewPositionY();
                lfo_view_.setViewPosition(0, std::max(std::min(seen, top),
                                                      bottom - lfo_view_.getHeight()));
            }
        }
    }
}

bool ModulationView::maps_from_elsewhere() const
{
    return view_.mapping
           && std::ranges::count(view_.lfos, *view_.mapping, &ModulationModel::LfoView::id) == 0;
}

void ModulationView::show_values()
{
    add_track_lfo_.setEnabled(view_.track.has_value());
    cancel_.setVisible(maps_from_elsewhere());
    for (std::size_t n = 0; n < lfos_.size() && n < view_.lfos.size(); ++n) {
        const auto& lfo = view_.lfos[n];
        LfoRow& row = *lfos_[n];
        row.name.setButtonText(juce::String(lfo.name + " " + lfo.waveform));
        row.name.setToggleState(view_.selected == lfo.id, juce::dontSendNotification);
        row.rate.setValue(lfo.rate_hz, juce::dontSendNotification);
        const bool picked = view_.mapping == lfo.id;
        row.map.setButtonText(picked ? "Cancel" : "Map");
        row.map.setToggleState(picked, juce::dontSendNotification);
    }
    for (std::size_t n = 0; n < amounts_.size() && n < view_.amounts.size(); ++n) {
        const auto& amount = view_.amounts[n];
        AmountRow& row = *amounts_[n];
        row.destination.setText(juce::String(amount.destination), juce::dontSendNotification);
        row.strength.setValue(ModulationModel::control_from_strength(amount.strength),
                              juce::dontSendNotification);
        row.curve.setText(juce::String(amount.curve), juce::dontSendNotification);
        row.mode.setText(juce::String(amount.mode), juce::dontSendNotification);
    }
    juce::String panel = "Mappings";
    if (maps_from_elsewhere()) {
        panel = "Click a volume in the mixer or a CV level to map "
                + juce::String(view_.mapping_source);
    } else if (view_.selected) {
        const auto lfo = std::ranges::find(view_.lfos, *view_.selected, &ModulationModel::LfoView::id);
        if (lfo != view_.lfos.end()) {
            panel = juce::String(lfo->name) + " mappings";
        }
        if (view_.amounts.empty()) {
            panel += view_.mapping == view_.selected ? ": click a volume in the mixer or a CV level"
                                   : ": none (press Map)";
        }
    } else if (!view_.lfos.empty()) {
        panel += ": pick an LFO";
    }
    panel_title_.setText(panel, juce::dontSendNotification);
}

void ModulationView::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId).darker(0.1f));
    g.setColour(juce::Colours::grey.withAlpha(0.4f));
    g.drawVerticalLine(lfo_width + 4, 2.0f, static_cast<float>(getHeight() - 2));
    if (!message_.empty()) {
        g.setColour(juce::Colours::orange);
        g.drawFittedText(juce::String(message_),
                         getLocalBounds().removeFromBottom(row_height).reduced(4, 0),
                         juce::Justification::centredLeft, 1, 1.0f);
    }
}

void ModulationView::resized()
{
    auto area = getLocalBounds().reduced(4, 2);
    if (!message_.empty()) {
        area.removeFromBottom(row_height);
    }
    auto left = area.removeFromLeft(lfo_width);
    area.removeFromLeft(8);
    auto header = left.removeFromTop(title_height);
    add_track_lfo_.setBounds(header.removeFromRight(90));
    header.removeFromRight(4);
    add_project_lfo_.setBounds(header.removeFromRight(100));
    title_.setBounds(header);
    auto panel_header = area.removeFromTop(title_height);
    cancel_.setBounds(panel_header.removeFromRight(64));
    panel_title_.setBounds(panel_header);

    // A list as wide as its viewport, less the scroll bar, and as high as its
    // rows; its scroll position stays.
    const auto lay_out = [](juce::Viewport& view, juce::Component& list,
                            juce::Rectangle<int> bounds, std::size_t rows) {
        view.setBounds(bounds);
        list.setSize(std::max(0, bounds.getWidth() - scroll_bar_width),
                     static_cast<int>(rows) * (row_height + row_gap));
        return list.getLocalBounds();
    };
    left = lay_out(lfo_view_, lfo_list_, left, lfos_.size());
    area = lay_out(amount_view_, amount_list_, area, amounts_.size());
    for (auto& row : lfos_) {
        left.removeFromTop(row_gap);
        auto line = left.removeFromTop(row_height);
        row->remove.setBounds(line.removeFromRight(24));
        line.removeFromRight(4);
        row->map.setBounds(line.removeFromRight(56));
        line.removeFromRight(4);
        row->name.setBounds(line.removeFromLeft(130));
        line.removeFromLeft(4);
        row->rate.setBounds(line);
    }
    for (auto& row : amounts_) {
        area.removeFromTop(row_gap);
        auto line = area.removeFromTop(row_height);
        row->destination.setBounds(line.removeFromLeft(140));
        row->remove.setBounds(line.removeFromRight(24));
        line.removeFromRight(4);
        row->mode.setBounds(line.removeFromRight(56));
        row->curve.setBounds(line.removeFromRight(72));
        row->strength.setBounds(line);
    }
}

} // namespace evenflow::app
