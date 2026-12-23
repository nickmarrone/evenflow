// SPDX-License-Identifier: AGPL-3.0-or-later

#include "parameter_panel.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include "keyboard_focus.hpp"
#include "modulated_control.hpp"
#include "value_slider.hpp"

#include <algorithm>
#include <functional>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int row_height = 28;
constexpr int top_height = 30;
constexpr int said_height = 22;
constexpr int gap = 6;
constexpr int name_width = 150;
constexpr int modulated_width = 64;
constexpr int choose_width = 26;

} // namespace

// One parameter: its name and a slider for its value. Made for one parameter
// and one range; a row for another is made anew.
class ParameterPanel::Row final : public juce::Component {
public:
    // With `ordered` it can be moved among those chosen.
    Row(const ParameterPanelModel::Row& row, bool ordered, ParameterPanel& panel)
        : id_(row.id), range_(row.control), ordered_(ordered), slider_(row.control)
    {
        const juce::String title(row.name);
        setTitle(title);
        name_.setTitle("Name");
        slider_.setTitle("Value");
        modulated_.now.setTitle("Value now");
        modulated_.map.setTitle("Map");
        chosen_.setTitle("In the panel");
        chosen_.setTooltip("Whether the panel shows this parameter once some are chosen");
        keep_focus_away(chosen_);
        // Later, since the row may go with it.
        chosen_.onClick = [this, &panel] {
            later(panel, [id = id_, on = chosen_.getToggleState()](ParameterPanel& it) {
                it.chose(it.model_.choose(id, on));
            });
        };
        addAndMakeVisible(chosen_);
        for (auto* const button : {&earlier_, &later_}) {
            keep_focus_away(*button);
            const bool earlier = button == &earlier_;
            button->setTitle(earlier ? "Move up" : "Move down");
            button->setTooltip(earlier ? "Moves it up in the panel" : "Moves it down in the panel");
            button->onClick = [this, earlier, &panel] {
                later(panel, [id = id_, earlier](ParameterPanel& it) {
                    it.chose(it.model_.move_chosen(id, earlier));
                });
            };
            addChildComponent(*button);
            button->setVisible(ordered);
        }
        name_.setText(title, juce::dontSendNotification);
        name_.setTooltip(row.module.empty() ? juce::String(row.name)
                                            : juce::String(row.module + ": " + row.name));
        name_.setMinimumHorizontalScale(0.8f);
        addAndMakeVisible(name_);

        if (row.stepped) {
            slider_.setRange(range_.min, range_.max, 1.0);
        }
        slider_.setSliderStyle(juce::Slider::LinearHorizontal);
        slider_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 80, row_height - 4);
        keep_focus_away(slider_);
        slider_.setTooltip("Double-click for the default");
        slider_.setValue(row.value, juce::dontSendNotification);
        slider_.onValueChange = [this, &panel] { panel.edited(id_, slider_.getValue(), slider_.gesture()); };
        addAndMakeVisible(slider_);

        addChildComponent(modulated_.now);
        // Over the slider while a Source is picked to map (MOD-10).
        modulated_.map.setTooltip("Modulates this parameter with the Source picked");
        modulated_.map.onClick = [this, &panel] { panel.mapped(id_); };
        addChildComponent(modulated_.tag);
        addChildComponent(modulated_.map);
    }

    [[nodiscard]] bool is_for(const ParameterPanelModel::Row& row, bool ordered) const
    {
        return row.id == id_ && ordered == ordered_ && row.control.min == range_.min && row.control.max == range_.max
               && row.control.default_value == range_.default_value
               && row.control.decimals == range_.decimals
               && name_.getText() == juce::String(row.name);
    }

    void show(const ParameterPanelModel::Row& row)
    {
        slider_.follow(row.modulation.shown(row.value));
        chosen_.setToggleState(row.chosen, juce::dontSendNotification);
        // MOD-6: the mark, and the value moving. VOX-5: what a voice gets, said before it
        // is mapped.
        if (modulated_.show(slider_, row.modulation,
                            [this](double value) { return slider_.getTextFromValue(value); },
                            row.mappable, row.voices)) {
            resized();
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(4, 2);
        chosen_.setBounds(area.removeFromLeft(choose_width));
        if (ordered_) {
            later_.setBounds(area.removeFromRight(choose_width));
            earlier_.setBounds(area.removeFromRight(choose_width));
            area.removeFromRight(gap);
        }
        name_.setBounds(area.removeFromLeft(name_width));
        area.removeFromLeft(gap);
        modulated_.map.setBounds(area);
        if (modulated_.now.isVisible()) {
            modulated_.now.setBounds(area.removeFromRight(modulated_width));
        }
        if (modulated_.tag.isVisible()) {
            modulated_.tag.setBounds(area.removeFromRight(modulated_.tag.wanted_width()));
        }
        slider_.setBounds(area);
    }

private:
    static void later(ParameterPanel& panel, std::function<void(ParameterPanel&)> what)
    {
        juce::MessageManager::callAsync(
            [safe = juce::Component::SafePointer<ParameterPanel>(&panel), what = std::move(what)] {
                if (safe != nullptr) {
                    what(*safe);
                }
            });
    }

    std::uint32_t id_;
    ControlSpec range_;
    bool ordered_;
    juce::ToggleButton chosen_;
    juce::TextButton earlier_{"^"};
    juce::TextButton later_{"v"};
    juce::Label name_;
    ValueSlider slider_;
    ModulatedControl modulated_;
};

ParameterPanel::ParameterPanel(ParameterPanelModel& model) : model_(model)
{
    search_.setTextToShowWhenEmpty("Search parameters", parts::to_juce(look::muted));
    search_.setSelectAllWhenFocused(true);
    search_.onTextChange = [this] {
        model_.set_search(search_.getText().toStdString());
        update();
    };
    search_.setTitle("Search");
    said_.setTitle("Message");
    list_.setTitle("Parameters");
    addAndMakeVisible(search_);

    refresh_.setTooltip("Reads the plugin's values again");
    keep_focus_away(refresh_);
    refresh_.onClick = [this] {
        model_.refresh();
        update();
    };
    addAndMakeVisible(refresh_);

    show_all_.setTooltip("Lists every parameter, or only those chosen with their tick");
    show_all_.onClick = [this] {
        model_.set_show_all(show_all_.getToggleState());
        update();
    };
    add_touched_.setTooltip("Puts each control you touch in the plugin's window into the panel");
    add_touched_.onClick = [this] { model_.set_add_touched(add_touched_.getToggleState()); };
    for (auto* const button : {&show_all_, &add_touched_}) {
        keep_focus_away(*button);
        addAndMakeVisible(*button);
    }

    said_.setColour(juce::Label::textColourId, parts::to_juce(look::warning));
    said_.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(said_);

    list_.setRowHeight(row_height);
    list_.setMouseClickGrabsKeyboardFocus(false); // the arrows go along the rows
    addAndMakeVisible(list_);
    setSize(preferred_width, preferred_height);
    update();
}

ParameterPanel::~ParameterPanel() = default;

void ParameterPanel::resized()
{
    auto area = getLocalBounds().reduced(gap);
    auto top = area.removeFromTop(top_height);
    refresh_.setBounds(top.removeFromRight(80));
    top.removeFromRight(gap);
    search_.setBounds(top);
    auto choice = area.removeFromTop(top_height);
    show_all_.setBounds(choice.removeFromLeft(110));
    add_touched_.setBounds(choice.removeFromLeft(130));
    area.removeFromTop(gap);
    said_.setBounds(area.removeFromBottom(said_height));
    list_.setBounds(area);
}

void ParameterPanel::update()
{
    view_ = model_.view();
    // What the search field says follows the model when it was cleared by an
    // open(); typing is the model's own.
    if (search_.getText().toStdString() != view_.search) {
        search_.setText(juce::String(view_.search), juce::dontSendNotification);
    }
    said_.setText(juce::String(view_.message), juce::dontSendNotification);
    show_choice();
    list_.updateContent();
    list_.repaint();
}

void ParameterPanel::follow()
{
    if (const std::string message = model_.follow(); !message.empty()) {
        said_.setText(juce::String(message), juce::dontSendNotification);
    }
    view_ = model_.view();
    show_choice();
    list_.updateContent();
}

void ParameterPanel::show_choice()
{
    show_all_.setToggleState(view_.shows_all, juce::dontSendNotification);
    show_all_.setEnabled(view_.any_chosen);
    add_touched_.setToggleState(view_.adds_touched, juce::dontSendNotification);
}

void ParameterPanel::chose(const std::string& message)
{
    update();
    if (!message.empty()) {
        said_.setText(juce::String(message), juce::dontSendNotification);
    }
}

int ParameterPanel::getNumRows()
{
    return static_cast<int>(view_.rows.size());
}

juce::String ParameterPanel::getNameForRow(int row)
{
    return row >= 0 && static_cast<std::size_t>(row) < view_.rows.size()
               ? juce::String(view_.rows[static_cast<std::size_t>(row)].name)
               : juce::String();
}

juce::Component* ParameterPanel::refreshComponentForRow(int row, bool, juce::Component* existing)
{
    if (row < 0 || static_cast<std::size_t>(row) >= view_.rows.size()) {
        delete existing;
        return nullptr;
    }
    const auto& wanted = view_.rows[static_cast<std::size_t>(row)];
    const bool ordered = !view_.shows_all && wanted.chosen;
    auto* current = dynamic_cast<Row*>(existing);
    if (current == nullptr || !current->is_for(wanted, ordered)) {
        delete existing;
        current = new Row(wanted, ordered, *this);
    }
    current->show(wanted);
    return current;
}

void ParameterPanel::edited(std::uint32_t id, double value, Gesture gesture)
{
    // A slider callback: nothing may escape into JUCE (the model does not throw).
    const std::string message = model_.set_value(id, value, gesture);
    said_.setText(juce::String(message), juce::dontSendNotification);
    // The model's own view of the value, kept for the search to come back to;
    // the rows are not rebuilt while the slider is held.
    view_ = model_.view();
}

void ParameterPanel::mapped(std::uint32_t id)
{
    const std::string message = model_.map(id);
    said_.setText(juce::String(message), juce::dontSendNotification);
    // The button that was clicked hides at the next follow().
}

} // namespace evenflow::app
