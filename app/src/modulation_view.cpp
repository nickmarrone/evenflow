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
constexpr int curve_box_width = 48;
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
    map.setTooltip("Then click a volume in the mixer, a CV level, or the strength of a mapping "
                   "(of any LFO) to modulate it");
    remove.setTooltip("Removes this LFO and its mappings");
    for (auto* button : {&name, &map, &remove}) {
        keep_focus_away(*button);
    }
}

ModulationView::AmountRow::AmountRow(const ModulationModel::AmountView& amount)
    : id(amount.id), curve(ModulationModel::curve_control())
{
    const auto slider = [](const ControlSpec& control, const char* tooltip) {
        auto made = std::make_unique<ValueSlider>(control);
        made->setSliderStyle(juce::Slider::LinearHorizontal);
        made->setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
        made->setTooltip(tooltip);
        return made;
    };
    if (amount.mode == engine::ModulationMode::offset) {
        strength = slider(ModulationModel::strength_control(),
                          "Strength: how far the LFO moves it (double-click to reset)");
        map = std::make_unique<juce::TextButton>("Map");
        map->setTooltip("Modulates this strength with the LFO picked");
        map->setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
        keep_focus_away(*map);
        modulated.setJustificationType(juce::Justification::centredRight);
        mode.setButtonText("Offset");
        mode.setTooltip("Adds to what the control says. Click to make it a Range mapping, which "
                        "sets the value instead");
    } else {
        minimum = slider(amount.minimum_control, "Minimum: the value at the LFO's lowest");
        maximum = slider(amount.maximum_control,
                         "Maximum: the value at the LFO's highest; below the minimum, the "
                         "LFO works upside down");
        mode.setButtonText("Range");
        mode.setTooltip("Sets the value between the two, in place of the control. Click to make "
                        "it an Offset, which adds to what the control says");
    }
    curve.setSliderStyle(juce::Slider::LinearHorizontal);
    curve.setTextBoxStyle(juce::Slider::TextBoxRight, false, curve_box_width, row_height);
    curve.setTooltip("Curve: above 0 the LFO gets to its ends sooner, below 0 later "
                     "(double-click to make it straight)");
    polarity.setTooltip("Bipolar moves it both ways from where the control is, unipolar one way");
    remove.setTooltip("Removes this mapping");
    keep_focus_away(polarity);
    keep_focus_away(mode);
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
        if (amount.mode == engine::ModulationMode::range) {
            // Another CV output can have another span.
            structure += "r" + std::to_string(amount.maximum_control.max);
        }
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
        auto row = std::make_unique<AmountRow>(amount);
        const engine::AmountId id = amount.id;
        if (amount.mode == engine::ModulationMode::offset) {
            row->strength->onValueChange = [this, id, &slider = *row->strength] {
                done(model_.set_strength(
                    id, ModulationModel::strength_from_control(slider.getValue()),
                    slider.gesture()));
            };
            row->map->onClick = [this, id] { done(model_.click_amount(id)); };
            amount_list_.addAndMakeVisible(*row->strength);
            amount_list_.addChildComponent(*row->map); // over the slider
            amount_list_.addChildComponent(row->modulated);
        } else {
            row->minimum->onValueChange = [this, id, &slider = *row->minimum] {
                done(model_.set_minimum(id, slider.getValue(), slider.gesture()));
            };
            row->maximum->onValueChange = [this, id, &slider = *row->maximum] {
                done(model_.set_maximum(id, slider.getValue(), slider.gesture()));
            };
            amount_list_.addAndMakeVisible(*row->minimum);
            amount_list_.addAndMakeVisible(*row->maximum);
        }
        row->curve.onValueChange = [this, id, &slider = row->curve] {
            done(model_.set_curve(id, ModulationModel::curve_from_control(slider.getValue()),
                                  slider.gesture()));
        };
        row->polarity.onClick = [this, id, &button = row->polarity] {
            done(model_.set_unipolar(id, !button.getToggleState()));
        };
        row->mode.onClick = [this, id, offset = amount.mode == engine::ModulationMode::offset] {
            done(model_.set_mode(id, offset ? engine::ModulationMode::range
                                            : engine::ModulationMode::offset));
        };
        row->remove.onClick = [this, id] { done(model_.remove_amount(id)); };
        amount_list_.addAndMakeVisible(row->destination);
        amount_list_.addAndMakeVisible(row->curve);
        if (amount.mode == engine::ModulationMode::offset) {
            amount_list_.addAndMakeVisible(row->polarity);
        }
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
    bool relaid = false; // a row has made or lost room for a value moving
    for (std::size_t n = 0; n < amounts_.size() && n < view_.amounts.size(); ++n) {
        const auto& amount = view_.amounts[n];
        AmountRow& row = *amounts_[n];
        // A track's name can be in any script.
        const auto destination = juce::String::fromUTF8(amount.destination.c_str());
        row.destination.setText(destination, juce::dontSendNotification);
        row.destination.setTooltip(destination); // the row may be too narrow for it
        if (row.strength) {
            row.strength->follow(ModulationModel::control_from_strength(amount.strength));
            // MOD-6: the mark, and the value moving.
            const bool was_visible = row.modulated.isVisible();
            show_modulation(*row.strength, row.modulated, amount.modulated, amount.driven);
            relaid = relaid || row.modulated.isVisible() != was_visible;
            if (row.modulated.isVisible()) {
                row.modulated.setText(
                    amount.modulated_strength
                        ? row.strength->getTextFromValue(
                              ModulationModel::control_from_strength(*amount.modulated_strength))
                        : juce::String("~"),
                    juce::dontSendNotification);
            }
            row.map->setVisible(view_.mapping.has_value());
        } else {
            row.minimum->follow(amount.minimum);
            row.maximum->follow(amount.maximum);
        }
        row.curve.follow(ModulationModel::control_from_curve(amount.curve));
        row.polarity.setButtonText(amount.unipolar ? "Unipolar" : "Bipolar");
        row.polarity.setToggleState(amount.unipolar, juce::dontSendNotification);
    }
    if (relaid) {
        resized();
    }
    juce::String panel = "Mappings";
    if (maps_from_elsewhere()) {
        panel = "Click a volume, a CV level, a plugin's parameter or a strength to map "
                + juce::String::fromUTF8(view_.mapping_source.c_str());
    } else if (view_.selected) {
        const auto lfo = std::ranges::find(view_.lfos, *view_.selected, &ModulationModel::LfoView::id);
        if (lfo != view_.lfos.end()) {
            panel = juce::String(lfo->name) + " mappings";
        }
        if (view_.mapping) {
            panel += ": click a volume, a CV level, a plugin's parameter or a strength";
        } else if (view_.amounts.empty()) {
            panel += ": none (press Map)";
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
        row->destination.setBounds(line.removeFromLeft(std::max(140, line.getWidth() / 4)));
        row->remove.setBounds(line.removeFromRight(24));
        line.removeFromRight(4);
        row->mode.setBounds(line.removeFromRight(56));
        line.removeFromRight(4);
        row->curve.setBounds(line.removeFromRight(120));
        line.removeFromRight(4);
        if (row->strength) {
            row->polarity.setBounds(line.removeFromRight(64));
            line.removeFromRight(4);
            if (row->modulated.isVisible()) {
                row->modulated.setBounds(line.removeFromRight(text_box_width));
            }
            row->strength->setBounds(line);
            row->map->setBounds(line);
        } else {
            row->minimum->setBounds(line.removeFromLeft(line.getWidth() / 2));
            row->maximum->setBounds(line);
        }
    }
}

} // namespace evenflow::app
