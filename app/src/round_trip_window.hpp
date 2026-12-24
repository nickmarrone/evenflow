// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "tool_window.hpp"

#include <evenflow/app/audio_settings.hpp>
#include <evenflow/app/round_trip_flow.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace evenflow::app {

// *Measure round trip* (LAT-7): the user joins an output to an input with a cable, a test
// sound goes out on that output alone, and what was measured can be made the correction.
// It says what it will do before it sends anything.
class RoundTripPage final : public juce::Component, private juce::Timer {
public:
    // `settings` are those the audio runs on: no CV output of theirs is offered.
    // `on_use` takes the correction in ms.
    RoundTripPage(const AudioSettings& settings, std::unique_ptr<RoundTripFlow> flow,
                  std::function<void(double ms)> on_use);

    // Ends a sound that is on its way.
    void stop();

    void resized() override;

private:
    void timerCallback() override;
    void go_on();
    void show_step();
    void close();

    std::unique_ptr<RoundTripFlow> flow_;
    std::function<void(double ms)> on_use_;
    std::vector<std::uint32_t> output_channels_; // of each item
    juce::Label heading_;
    juce::Label output_caption_{{}, "Out of"};
    juce::ComboBox output_;
    juce::Label input_caption_{{}, "into"};
    juce::ComboBox input_;
    juce::Label text_;
    juce::TextButton cancel_{"Cancel"};
    juce::TextButton go_on_;
};

using RoundTripWindow = ToolWindow<RoundTripPage>;

} // namespace evenflow::app
