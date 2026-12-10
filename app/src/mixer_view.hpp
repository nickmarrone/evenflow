// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "meter_bar.hpp"
#include "value_slider.hpp"

#include <evenflow/app/mixer_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace evenflow::app {

// The mixer strips (UI-1): one under each Grid column, in the same column, and
// one for Main after the last. A track's strip has its volume (MIX-1), pan
// (MIX-2), a Mute button (MIX-3) and a Solo button (MIX-4); Main's has its
// volume (MIX-7). Every strip, Main's too, has its meter (MIX-5) above the
// controls: the view polls the engine for the levels on its refresh timer.
//
// Volume and pan are ValueSliders, so they take typed values, reset on a
// double-click and show their value while dragged (UI-21). A Solo button
// soloes its track alone; with Shift held it adds to the tracks already
// soloed.
//
// The model must outlive the view.
class MixerView final : public juce::Component, private juce::Timer {
public:
    // Matches the height the strips need.
    static constexpr int preferred_height = 142;

    explicit MixerView(MixerModel& model);
    ~MixerView() override;

    MixerView(const MixerView&) = delete;
    MixerView& operator=(const MixerView&) = delete;
    MixerView(MixerView&&) = delete;
    MixerView& operator=(MixerView&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    struct Strip {
        Strip();
        ValueSlider volume;
        ValueSlider pan;
        juce::TextButton mute{"Mute"};
        juce::TextButton solo{"Solo"};
        juce::Label name;
        MeterBar meter;
    };

    void timerCallback() override;
    void show_state();
    void add_strip(std::size_t track);
    void layout(Strip& strip, int column);

    MixerModel& model_;
    double last_poll_ms_ = 0.0;
    std::vector<std::unique_ptr<Strip>> strips_; // the tracks'
    std::unique_ptr<Strip> main_;
};

} // namespace evenflow::app
