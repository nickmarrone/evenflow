// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "source_tags.hpp"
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
    // The tag, of what moves it, whose list it opens, and while a hand holds the control
    // the button that releases it. What the slider shows of it is the slider's.
    void show_sources(const ControlModulation& modulation);
    void set_name(const juce::String& name); // only what it says
    // The Source, by its kind and tag, that waits for what it is to move; none when
    // no mapping is being made, or this control cannot be moved.
    void offer_mapping(std::optional<look::Source> source, const juce::String& tag = {});
    // For the Source that waits in the window, if it can move this.
    void offer_mapping(bool can, const std::string& voices = {});
    [[nodiscard]] MapButton& map_button() noexcept { return map_; }

    // The user has changed it.
    std::function<void()> on_change;
    // Shows `value`, which the model has now, unless the user is moving the slider.
    void follow(double value);
    // Name, slider and value beside each other, in place of the first and the last over the
    // slider: for a bar.
    void set_in_a_row(bool in_a_row);
    // Room at the right end of the slider for something else.
    void keep(int room);

    std::function<void()> on_map; // maps the waiting Source to it

    void paint(juce::Graphics& g) override;
    void resized() override;
    void enablementChanged() override;

private:
    void show_value();
    void offered();

    juce::String name_;
    ValueSlider slider_;
    TypingLabel value_;
    juce::TextButton release_{"Release"};
    SourceTag tag_;
    MapButton map_;
    bool held_ = false;
    std::optional<engine::ModulationDestination> destination_;
    int room_ = 0;
    bool in_a_row_ = false;
};

} // namespace evenflow::app
