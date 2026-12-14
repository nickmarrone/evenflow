// SPDX-License-Identifier: AGPL-3.0-or-later

#include "parameter_panel.hpp"

#include "keyboard_focus.hpp"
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

} // namespace

// One parameter: its name and a slider for its value. Made for one parameter
// and one range; a row for another is made anew.
class ParameterPanel::Row final : public juce::Component {
public:
    Row(const ParameterPanelModel::Row& row, ParameterPanel& panel)
        : id_(row.id), range_(row.control), slider_(row.control)
    {
        const juce::String title(row.name);
        setTitle(title);
        name_.setTitle("Name");
        slider_.setTitle("Value");
        modulated_.setTitle("Value now");
        map_.setTitle("Map");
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
        slider_.onValueChange = [this, &panel] { panel.edited(id_, slider_.getValue()); };
        addAndMakeVisible(slider_);

        modulated_.setJustificationType(juce::Justification::centredRight);
        addChildComponent(modulated_);
        // Over the slider while a Source is picked to map (MOD-10).
        map_.setTooltip("Modulates this parameter with the Source picked");
        map_.setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
        map_.onClick = [this, &panel] { panel.mapped(id_); };
        keep_focus_away(map_);
        addChildComponent(map_);
    }

    [[nodiscard]] bool is_for(const ParameterPanelModel::Row& row) const
    {
        return row.id == id_ && row.control.min == range_.min && row.control.max == range_.max
               && row.control.default_value == range_.default_value
               && row.control.decimals == range_.decimals
               && name_.getText() == juce::String(row.name);
    }

    void show(const ParameterPanelModel::Row& row)
    {
        slider_.follow(row.value);
        // MOD-6: the mark, and the value moving.
        const bool was_visible = modulated_.isVisible();
        show_modulation(slider_, modulated_, row.modulated, row.driven);
        if (modulated_.isVisible() != was_visible) {
            resized();
        }
        if (modulated_.isVisible()) {
            modulated_.setText(row.modulated_value
                                   ? slider_.getTextFromValue(*row.modulated_value)
                                   : juce::String("~"),
                               juce::dontSendNotification);
        }
        map_.setVisible(row.mappable);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(4, 2);
        name_.setBounds(area.removeFromLeft(name_width));
        area.removeFromLeft(gap);
        map_.setBounds(area);
        if (modulated_.isVisible()) {
            modulated_.setBounds(area.removeFromRight(modulated_width));
        }
        slider_.setBounds(area);
    }

private:
    std::uint32_t id_;
    ControlSpec range_;
    juce::Label name_;
    ValueSlider slider_;
    juce::Label modulated_;
    juce::TextButton map_{"Map here"};
};

ParameterPanel::ParameterPanel(ParameterPanelModel& model) : model_(model)
{
    search_.setTextToShowWhenEmpty("Search parameters", juce::Colours::grey);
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

    said_.setColour(juce::Label::textColourId, juce::Colours::orange);
    said_.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(said_);

    list_.setRowHeight(row_height);
    keep_focus_away(list_);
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
    list_.updateContent();
    list_.repaint();
}

void ParameterPanel::follow()
{
    view_ = model_.view();
    list_.updateContent();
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
    auto* current = dynamic_cast<Row*>(existing);
    if (current == nullptr || !current->is_for(wanted)) {
        delete existing;
        current = new Row(wanted, *this);
    }
    current->show(wanted);
    return current;
}

void ParameterPanel::edited(std::uint32_t id, double value)
{
    // A slider callback: nothing may escape into JUCE (the model does not throw).
    const std::string message = model_.set_value(id, value);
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
