// SPDX-License-Identifier: AGPL-3.0-or-later

#include "parameter_panel.hpp"

#include "value_slider.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int row_height = 28;
constexpr int top_height = 30;
constexpr int said_height = 22;
constexpr int gap = 6;
constexpr int name_width = 150;

juce::String text_of(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str(), static_cast<int>(text.size()));
}

} // namespace

// One parameter: its name and a slider for its value. Made for one parameter
// and one range; a row for another is made anew.
class ParameterPanel::Row final : public juce::Component {
public:
    Row(ParameterPanelModel::Row row, std::function<void(std::uint32_t, double)> edited)
        : id_(row.id), range_(row.control), slider_(row.control), edited_(std::move(edited))
    {
        name_.setText(text_of(row.name), juce::dontSendNotification);
        name_.setTooltip(row.module.empty() ? text_of(row.name)
                                            : text_of(row.module) + ": " + text_of(row.name));
        name_.setMinimumHorizontalScale(0.8f);
        addAndMakeVisible(name_);

        if (row.stepped) {
            slider_.setRange(range_.min, range_.max, 1.0);
        }
        slider_.setSliderStyle(juce::Slider::LinearHorizontal);
        slider_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 80, row_height - 4);
        slider_.setWantsKeyboardFocus(false);
        slider_.setMouseClickGrabsKeyboardFocus(false);
        slider_.setTooltip("Double-click for the default");
        slider_.setValue(row.value, juce::dontSendNotification);
        slider_.onValueChange = [this] { edited_(id_, slider_.getValue()); };
        addAndMakeVisible(slider_);
    }

    [[nodiscard]] bool is_for(const ParameterPanelModel::Row& row) const
    {
        return row.id == id_ && row.control.min == range_.min && row.control.max == range_.max
               && row.control.default_value == range_.default_value
               && row.control.decimals == range_.decimals
               && name_.getText() == text_of(row.name);
    }

    // The value the model has, unless the user is moving the slider.
    void show(double value)
    {
        if (!slider_.isMouseButtonDown() && std::abs(slider_.getValue() - value) > 1e-12) {
            slider_.setValue(value, juce::dontSendNotification);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(4, 2);
        name_.setBounds(area.removeFromLeft(name_width));
        area.removeFromLeft(gap);
        slider_.setBounds(area);
    }

private:
    std::uint32_t id_;
    ControlSpec range_;
    juce::Label name_;
    ValueSlider slider_;
    std::function<void(std::uint32_t, double)> edited_;
};

ParameterPanel::ParameterPanel(ParameterPanelModel& model) : model_(model)
{
    search_.setTextToShowWhenEmpty("Search parameters", juce::Colours::grey);
    search_.setSelectAllWhenFocused(true);
    search_.onTextChange = [this] {
        model_.set_search(search_.getText().toStdString());
        update();
    };
    addAndMakeVisible(search_);

    refresh_.setTooltip("Reads the plugin's values again");
    refresh_.setWantsKeyboardFocus(false);
    refresh_.setMouseClickGrabsKeyboardFocus(false);
    refresh_.onClick = [this] {
        model_.refresh();
        update();
    };
    addAndMakeVisible(refresh_);

    said_.setColour(juce::Label::textColourId, juce::Colours::orange);
    said_.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(said_);

    list_.setRowHeight(row_height);
    list_.setWantsKeyboardFocus(false);
    list_.setMouseClickGrabsKeyboardFocus(false);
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
        search_.setText(text_of(view_.search), juce::dontSendNotification);
    }
    said_.setText(text_of(view_.message), juce::dontSendNotification);
    list_.updateContent();
    list_.repaint();
}

int ParameterPanel::getNumRows()
{
    return static_cast<int>(view_.rows.size());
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
        current = new Row(wanted, [this](std::uint32_t id, double value) { edited(id, value); });
    }
    current->show(wanted.value);
    return current;
}

void ParameterPanel::edited(std::uint32_t id, double value)
{
    // A slider callback: nothing may escape into JUCE (the model does not throw).
    const std::string message = model_.set_value(id, value);
    said_.setText(text_of(message), juce::dontSendNotification);
    // The model's own view of the value, kept for the search to come back to;
    // the rows are not rebuilt while the slider is held.
    view_ = model_.view();
}

ParameterWindow::ParameterWindow(ParameterPanelModel& model)
    : DocumentWindow("Parameters",
                     juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                         juce::ResizableWindow::backgroundColourId),
                     DocumentWindow::closeButton)
{
    panel_ = new ParameterPanel(model);
    setContentOwned(panel_, true);
    setUsingNativeTitleBar(true);
    setResizable(true, false);
    centreWithSize(getWidth(), getHeight());
}

void ParameterWindow::show_for(ParameterPanelModel& model, engine::DeviceId device,
                               const std::string& title)
{
    model.open(device, title);
    setName(text_of(title));
    panel_->update();
    setVisible(true);
    toFront(true);
}

} // namespace evenflow::app
