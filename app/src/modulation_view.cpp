// SPDX-License-Identifier: AGPL-3.0-or-later

#include "modulation_view.hpp"

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 10;
constexpr int row_height = 22;
constexpr int row_gap = 2;
constexpr int title_height = 22;
constexpr int lfo_width = 360;
constexpr int text_box_width = 64;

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
    add_lfo_.setTooltip("Adds a sine LFO to the selected track");
    keep_focus_away(add_lfo_);
    add_lfo_.onClick = [this] { done(model_.add_lfo(view_.target)); };
    addAndMakeVisible(title_);
    addAndMakeVisible(add_lfo_);
    addAndMakeVisible(panel_title_);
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
    repaint();
    // The rows follow once the click that made the edit is over: an edit can
    // remove the row the click was on.
    triggerAsyncUpdate();
}

void ModulationView::refresh()
{
    ModulationModel::View view = model_.view();
    if (view.shown != view_.shown || view.target != view_.target) {
        message_.clear(); // what was said was about another track
    }
    view_ = std::move(view);
    std::string structure = view_.shown ? std::to_string(view_.target.project) + ":"
                                              + std::to_string(static_cast<std::uint64_t>(view_.target.track))
                                        : std::string("none");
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
        row->rate.onValueChange = [this, id, &r] {
            done(model_.set_lfo_rate(view_.target, id, r.rate.getValue(), r.rate.gesture()));
        };
        row->map.onClick = [this, id] {
            if (model_.mapping()) {
                model_.cancel_mapping();
            } else {
                model_.start_mapping(id);
            }
            triggerAsyncUpdate();
        };
        row->remove.onClick = [this, id] { done(model_.remove_lfo(view_.target, id)); };
        addAndMakeVisible(row->name);
        addAndMakeVisible(row->rate);
        addAndMakeVisible(row->map);
        addAndMakeVisible(row->remove);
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
        addAndMakeVisible(row->destination);
        addAndMakeVisible(row->strength);
        addAndMakeVisible(row->curve);
        addAndMakeVisible(row->mode);
        addAndMakeVisible(row->remove);
        amounts_.push_back(std::move(row));
    }
    resized();
    repaint();
}

void ModulationView::show_values()
{
    add_lfo_.setEnabled(view_.shown);
    for (std::size_t n = 0; n < lfos_.size() && n < view_.lfos.size(); ++n) {
        const auto& lfo = view_.lfos[n];
        LfoRow& row = *lfos_[n];
        row.name.setButtonText(juce::String(lfo.name + " " + lfo.waveform));
        row.name.setToggleState(view_.selected == lfo.id, juce::dontSendNotification);
        row.rate.setValue(lfo.rate_hz, juce::dontSendNotification);
        const bool picked = view_.mapping && view_.selected == lfo.id;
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
    if (view_.selected) {
        const auto lfo = std::ranges::find(view_.lfos, *view_.selected, &ModulationModel::LfoView::id);
        if (lfo != view_.lfos.end()) {
            panel = juce::String(lfo->name) + " mappings";
        }
        if (view_.amounts.empty()) {
            panel += view_.mapping ? ": click a volume in the mixer or a CV level"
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
    auto left = area.removeFromLeft(lfo_width);
    area.removeFromLeft(8);
    auto header = left.removeFromTop(title_height);
    add_lfo_.setBounds(header.removeFromRight(60));
    title_.setBounds(header);
    for (auto& row : lfos_) {
        left.removeFromTop(row_gap);
        auto line = left.removeFromTop(row_height);
        row->remove.setBounds(line.removeFromRight(24));
        line.removeFromRight(4);
        row->map.setBounds(line.removeFromRight(56));
        line.removeFromRight(4);
        row->name.setBounds(line.removeFromLeft(96));
        line.removeFromLeft(4);
        row->rate.setBounds(line);
    }
    panel_title_.setBounds(area.removeFromTop(title_height));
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
