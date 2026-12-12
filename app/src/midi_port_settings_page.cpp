// SPDX-License-Identifier: AGPL-3.0-or-later

#include "midi_port_settings_page.hpp"

#include <algorithm>
#include <exception>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int row_height = 28;
constexpr int gap = 6;
constexpr int switch_width = 70;
constexpr int offset_width = 150;

void never_take_focus(juce::Component& component)
{
    component.setWantsKeyboardFocus(false);
    component.setMouseClickGrabsKeyboardFocus(false);
}

} // namespace

// The port rows, rebuilt whenever the model changes. Remote is not offered
// yet: it comes with control mapping.
class MidiPortSettingsPage::Content final : public juce::Component {
public:
    explicit Content(MidiPortSettingsPage& page) : page_(page) { never_take_focus(*this); }

    void rebuild(int width)
    {
        width_ = width;
        removeAllChildren();
        owned_.clear();
        const auto rows = page_.model_.rows();
        int y = 0;
        header("MIDI inputs", y);
        section(rows, PortDirection::input, y);
        y += gap * 2;
        header("MIDI outputs", y);
        section(rows, PortDirection::output, y);
        setSize(width_, y + gap);
    }

private:
    template <class T, class... Args>
    T& make(int x, int y, int width, Args&&... args)
    {
        auto* item = new T(std::forward<Args>(args)...);
        owned_.add(item);
        addAndMakeVisible(item);
        item->setBounds(x, y, width, row_height);
        never_take_focus(*item);
        return *item;
    }

    void header(const juce::String& title, int& y)
    {
        auto& label = make<juce::Label>(0, y, width_, juce::String(), title);
        label.setFont(juce::FontOptions(16.0f, juce::Font::bold));
        auto& track = make<juce::Label>(width_ - offset_width - 2 * switch_width, y, switch_width,
                                        juce::String(), "Track");
        auto& sync = make<juce::Label>(width_ - offset_width - switch_width, y, switch_width,
                                       juce::String(), "Sync");
        auto& offset = make<juce::Label>(width_ - offset_width, y, offset_width, juce::String(),
                                         "Offset (ms)");
        for (auto* heading : {&track, &sync, &offset}) {
            heading->setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        }
        y += row_height + gap;
    }

    void section(const std::vector<MidiPortSettingsModel::Row>& rows, PortDirection direction,
                 int& y)
    {
        bool any = false;
        for (std::size_t index = 0; index < rows.size(); ++index) {
            if (rows[index].direction == direction) {
                port_row(index, rows[index], y);
                any = true;
            }
        }
        if (!any) {
            auto& none = make<juce::Label>(0, y, width_, juce::String(), "No ports.");
            none.setColour(juce::Label::textColourId, juce::Colours::grey);
            y += row_height + gap;
        }
    }

    void port_row(std::size_t index, const MidiPortSettingsModel::Row& port, int& y)
    {
        const int name_width = width_ - offset_width - 2 * switch_width;
        auto& name = make<juce::Label>(
            0, y, name_width, juce::String(),
            juce::String::fromUTF8(port.port.c_str())
                + (port.connected ? "" : "   (not connected)"));
        if (!port.connected) {
            name.setColour(juce::Label::textColourId, juce::Colours::grey);
        }
        auto& track = make<juce::ToggleButton>(name_width, y, switch_width, juce::String());
        track.setToggleState(port.choice.track, juce::dontSendNotification);
        track.onClick = [this, index, &track] {
            const bool on = track.getToggleState();
            page_.act([this, index, on] { return page_.model_.set_track(index, on); });
        };
        auto& sync = make<juce::ToggleButton>(name_width + switch_width, y, switch_width,
                                              juce::String());
        sync.setToggleState(port.choice.sync, juce::dontSendNotification);
        sync.onClick = [this, index, &sync] {
            const bool on = sync.getToggleState();
            page_.act([this, index, on] { return page_.model_.set_sync(index, on); });
        };
        auto& offset = make<juce::Slider>(name_width + 2 * switch_width, y, offset_width);
        offset.setSliderStyle(juce::Slider::LinearBar);
        offset.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 60, row_height - 6);
        offset.setRange(-100.0, 100.0, 0.1);
        offset.setDoubleClickReturnValue(true, 0.0);
        // Each change is written to the settings file: once per drag, not per step.
        offset.setChangeNotificationOnlyOnRelease(true);
        offset.setTextValueSuffix(" ms");
        offset.setNumDecimalPlacesToDisplay(1);
        offset.setValue(port.choice.offset_tenths_ms / 10.0, juce::dontSendNotification);
        offset.onValueChange = [this, index, &offset] {
            const double ms = offset.getValue();
            page_.act([this, index, ms] { return page_.model_.set_offset_ms(index, ms); });
        };
        y += row_height + gap;
    }

    MidiPortSettingsPage& page_;
    juce::OwnedArray<juce::Component> owned_;
    int width_ = preferred_width;
};

MidiPortSettingsPage::MidiPortSettingsPage(MidiPortSettingsModel& model)
    : model_(model), content_(std::make_unique<Content>(*this))
{
    never_take_focus(*this);
    help_.setText("Track sends a port's notes to and from the tracks. Sync sends and follows "
                  "its clock. Offset shifts everything on the port, clock and notes alike, "
                  "from -100 ms to +100 ms. These choices are saved, and are not yet applied "
                  "to MIDI timing or routing.",
                  juce::dontSendNotification);
    help_.setFont(juce::FontOptions(12.0f));
    help_.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    note_.setColour(juce::Label::textColourId, juce::Colours::orange);
    addAndMakeVisible(help_);
    addAndMakeVisible(note_);
    never_take_focus(view_);
    view_.setViewedComponent(content_.get(), false);
    view_.setScrollBarsShown(true, false);
    addAndMakeVisible(view_);
    if (!model_.load_trouble().empty()) {
        say("The saved MIDI port settings could not be read, so the defaults are used: "
            + model_.load_trouble());
    }
    setSize(preferred_width, preferred_height);
    refresh();
}

MidiPortSettingsPage::~MidiPortSettingsPage()
{
    view_.setViewedComponent(nullptr, false);
}

void MidiPortSettingsPage::resized()
{
    auto area = getLocalBounds().reduced(12);
    help_.setBounds(area.removeFromTop(52));
    area.removeFromTop(gap);
    note_.setBounds(area.removeFromBottom(row_height));
    view_.setBounds(area);
    content_->rebuild(std::max(300, view_.getMaximumVisibleWidth() - 4));
}

void MidiPortSettingsPage::refresh()
{
    content_->rebuild(std::max(300, view_.getMaximumVisibleWidth() - 4));
}

void MidiPortSettingsPage::say(const std::string& message)
{
    note_.setText(juce::String::fromUTF8(message.c_str()), juce::dontSendNotification);
}

template <class Action>
void MidiPortSettingsPage::act(Action&& action)
{
    std::string message;
    try {
        message = action();
    } catch (const std::exception& problem) {
        message = std::string("Something went wrong: ") + problem.what();
    } catch (...) {
        message = "Something went wrong.";
    }
    say(message);
    // The switches and the slider already show the new value: no redraw.
}

MidiPortSettingsWindow::MidiPortSettingsWindow(MidiPortSettingsModel& model,
                                               juce::KeyListener* keys)
    : DocumentWindow("MIDI ports",
                     juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                         juce::ResizableWindow::backgroundColourId),
                     DocumentWindow::closeButton)
{
    page_ = new MidiPortSettingsPage(model);
    setContentOwned(page_, true);
    setUsingNativeTitleBar(true);
    setResizable(true, false);
    if (keys != nullptr) {
        addKeyListener(keys);
    }
    centreWithSize(getWidth(), getHeight());
    setVisible(true);
}

} // namespace evenflow::app
