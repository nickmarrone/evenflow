// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "typing.hpp"
#include "value_slider.hpp"

#include <evenflow/app/look.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>

namespace evenflow::app {

// A setting in a card or a tab, as on the approved sheet: its name and its value
// over a slider. It shows what moves it (UI-93), that a Source waiting to be mapped
// can move it, and that a hand has taken it over (MOD-24).
//
// The slider is the control, with the setting's name; the value can be clicked and
// typed.
class ControlCell final : public juce::Component {
public:
    static constexpr int height = 34;
    static constexpr int usual_width = 142;

    ControlCell(const juce::String& name, ControlSpec spec);

    [[nodiscard]] ValueSlider& slider() noexcept { return slider_; }

    // What moves the control. The tag is that of the first mapping, and `more` how
    // many there are beside it.
    struct Moved {
        ValueSlider::Shown mark{};
        juce::String tag{};
        int more = 0;
    };
    void show(const Moved& moved);
    // The Source, by its kind and tag, that waits for what it is to move; none when
    // no mapping is being made, or this control cannot be moved.
    void offer_mapping(std::optional<look::Source> source, const juce::String& tag = {});

    // The user has changed it.
    std::function<void()> on_change;
    // Shows `value`, which the model has now, unless the user is moving the slider.
    void follow(double value);
    // Room at the right end of the slider for something else.
    void keep(int room);

    std::function<void()> on_release; // gives a control taken over back to its Range
    std::function<void()> on_map; // maps the waiting Source to it

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    void enablementChanged() override;

private:
    [[nodiscard]] bool held() const { return moved_.mark.kind == look::Mark::held; }
    void show_value();

    juce::String name_;
    ValueSlider slider_;
    TypingLabel value_;
    juce::TextButton release_{"Release"};
    juce::TextButton map_;
    Moved moved_;
    int room_ = 0;
    std::optional<look::Source> offered_;
};

} // namespace evenflow::app
