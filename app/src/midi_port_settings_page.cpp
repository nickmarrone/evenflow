// SPDX-License-Identifier: AGPL-3.0-or-later

#include "midi_port_settings_page.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include "keyboard_focus.hpp"
#include "track_text.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <exception>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int row_height = 28;
constexpr int gap = 6;
constexpr int switch_width = 70;
constexpr int offset_width = 150;

} // namespace

// The port rows, rebuilt whenever the model changes.
class MidiPortSettingsPage::Content final : public juce::Component {
public:
    explicit Content(MidiPortSettingsPage& page) : page_(page) { keep_focus_away(*this); }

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
        answers(rows, y);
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
        keep_focus_away(*item);
        return *item;
    }

    void header(const juce::String& title, int& y)
    {
        auto& label = make<juce::Label>(0, y, width_, juce::String(), title);
        label.setFont(parts::font(15.0F, parts::Weight::semi_bold));
        auto& track = make<juce::Label>(width_ - offset_width - 2 * switch_width, y, switch_width,
                                        juce::String(), "Track");
        auto& sync = make<juce::Label>(width_ - offset_width - switch_width, y, switch_width,
                                       juce::String(), "Sync");
        auto& offset = make<juce::Label>(width_ - offset_width, y, offset_width, juce::String(),
                                         "Offset (ms)");
        auto& remote = make<juce::Label>(width_ - offset_width - 3 * switch_width, y, switch_width,
                                         juce::String(), "Remote");
        if (title == "MIDI inputs") {
            auto& mpe = make<juce::Label>(width_ - offset_width - 4 * switch_width, y,
                                          switch_width, juce::String(), "MPE");
            mpe.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
        }
        for (auto* heading : {&remote, &track, &sync, &offset}) {
            heading->setColour(juce::Label::textColourId, parts::to_juce(look::muted));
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
            none.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
            y += row_height + gap;
        }
    }

    // What pads get, of each output that answers.
    void answers(const std::vector<MidiPortSettingsModel::Row>& rows, int& y)
    {
        constexpr std::array states{
            std::pair{"Empty", &PadAnswers::empty},     std::pair{"Filled", &PadAnswers::filled},
            std::pair{"Waiting", &PadAnswers::waiting}, std::pair{"Playing", &PadAnswers::playing},
            std::pair{"Recording", &PadAnswers::recording}};
        constexpr int field_width = 76;
        const int left = width_ - static_cast<int>(states.size()) * field_width;
        bool first = true;
        for (std::size_t index = 0; index < rows.size(); ++index) {
            const MidiPortSettingsModel::Row& port = rows[index];
            if (port.direction != PortDirection::output || !port.choice.remote) {
                continue;
            }
            if (std::exchange(first, false)) {
                y += gap * 2;
                auto& label =
                    make<juce::Label>(0, y, left, juce::String(), "What a pad gets for its Slot");
                label.setFont(parts::font(15.0F, parts::Weight::semi_bold));
                for (std::size_t n = 0; n < states.size(); ++n) {
                    auto& heading = make<juce::Label>(left + static_cast<int>(n) * field_width, y,
                                                      field_width, juce::String(), states[n].first);
                    heading.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
                }
                y += row_height + gap;
            }
            make<juce::Label>(0, y, left, juce::String(), utf8(port.port));
            for (std::size_t n = 0; n < states.size(); ++n) {
                auto& field = make<juce::TextEditor>(left + static_cast<int>(n) * field_width, y,
                                                     field_width - gap);
                field.setTitle(utf8(port.port) + " "
                               + juce::String(states[n].first).toLowerCase());
                field.setWantsKeyboardFocus(true);
                field.setMouseClickGrabsKeyboardFocus(true);
                field.setInputRestrictions(3, "0123456789");
                field.setText(juce::String(port.choice.answers.*states[n].second), false);
                const auto take = [this, index, state = states[n].second, &field,
                                   before = field.getText()]() mutable {
                    // Once: the page is made anew by it, which takes the keys from the field.
                    if (const auto now = field.getText(); std::exchange(before, now) != now) {
                        page_.act([this, index, state, typed = field.getText().toStdString()] {
                            return page_.model_.set_answer(index, state, typed);
                        });
                    }
                };
                const auto taken = std::make_shared<std::function<void()>>(take);
                field.onReturnKey = [taken] { (*taken)(); };
                field.onFocusLost = [taken] { (*taken)(); };
            }
            y += row_height + gap;
        }
    }

    void port_row(std::size_t index, const MidiPortSettingsModel::Row& port, int& y)
    {
        const auto title = utf8(port.port);
        const int name_width = width_ - offset_width - 2 * switch_width;
        auto& name = make<juce::Label>(
            0, y, name_width - 2 * switch_width, juce::String(),
            utf8(port.port)
                + (port.connected ? "" : "   (not connected)"));
        if (!port.connected) {
            name.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
        }
        if (port.direction == PortDirection::input) {
            auto& mpe = make<juce::ToggleButton>(name_width - 2 * switch_width, y, switch_width,
                                                 juce::String());
            mpe.setTitle(title + " MPE");
            mpe.setToggleState(port.choice.mpe, juce::dontSendNotification);
            mpe.onClick = [this, index, &mpe] {
                const bool on = mpe.getToggleState();
                page_.act([this, index, on] { return page_.model_.set_mpe(index, on); });
            };
        }
        auto& remote = make<juce::ToggleButton>(name_width - switch_width, y, switch_width,
                                                juce::String());
        remote.setTitle(title + (port.direction == PortDirection::input ? " remote" : " answers"));
        remote.setToggleState(port.choice.remote, juce::dontSendNotification);
        remote.onClick = [this, index, &remote] {
            const bool on = remote.getToggleState();
            page_.act([this, index, on] { return page_.model_.set_remote(index, on); });
        };
        auto& track = make<juce::ToggleButton>(name_width, y, switch_width, juce::String());
        track.setTitle(title + " track");
        track.setToggleState(port.choice.track, juce::dontSendNotification);
        track.onClick = [this, index, &track] {
            const bool on = track.getToggleState();
            page_.act([this, index, on] { return page_.model_.set_track(index, on); });
        };
        auto& sync = make<juce::ToggleButton>(name_width + switch_width, y, switch_width,
                                              juce::String());
        sync.setTitle(title + " sync");
        sync.setToggleState(port.choice.sync, juce::dontSendNotification);
        sync.onClick = [this, index, &sync] {
            const bool on = sync.getToggleState();
            page_.act([this, index, on] { return page_.model_.set_sync(index, on); });
        };
        auto& offset = make<juce::Slider>(name_width + 2 * switch_width, y, offset_width);
        offset.setTitle(title + " offset");
        offset.setSliderStyle(juce::Slider::LinearBar);
        offset.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 60, row_height - 6);
        offset.setRange(-100.0, 100.0, 0.1);
        offset.setDoubleClickReturnValue(true, 0.0);
        // Each change is written to the settings file: once per drag, not per step.
        offset.setChangeNotificationOnlyOnRelease(true);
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
    keep_focus_away(*this);
    help_.setText("MPE is for a controller that bends and presses each note by itself and does not "
                  "say so. Remote lets the knobs and buttons of an input move what they are mapped "
                  "to, and lights up the pads and moves the faders of an output. Track sends a port's notes to and from the tracks. Sync sends clock to an "
                  "output, and makes the tempo follow the clock of an input, which can be one at "
                  "most. Offset shifts everything on the port, clock and notes alike, "
                  "from -100 ms to +100 ms; a negative one on an output makes everything else "
                  "wait, and one on an input cannot play notes before they arrive.",
                  juce::dontSendNotification);
    help_.setFont(parts::font(look::smallest_text));
    help_.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    note_.setColour(juce::Label::textColourId, parts::to_juce(look::warning));
    addAndMakeVisible(help_);
    note_.setTitle("Note");
    addAndMakeVisible(note_);
    keep_focus_away(view_);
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
    help_.setBounds(area.removeFromTop(80));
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
    note_.setText(utf8(message), juce::dontSendNotification);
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
    // Another row may have changed, or the edit been refused. The control that was
    // used still is on the stack, so it is drawn anew later.
    juce::MessageManager::callAsync([safe = juce::Component::SafePointer<MidiPortSettingsPage>(this)] {
        if (safe != nullptr) {
            safe->refresh();
        }
    });
}

} // namespace evenflow::app
