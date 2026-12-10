// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "value_slider.hpp"

#include <evenflow/engine/transport.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// The transport bar at the top of the window (UI-1, UI-2): play and stop,
// the position as bars.beats.ticks, and the tempo, which the user can type
// or drag (TR-4). It sends commands to the engine's transport and shows the
// state the audio thread reports. Without audio running, the transport does
// not move, so neither does the position.
//
// The transport must outlive the bar.
class TransportBar final : public juce::Component, private juce::Timer {
public:
    explicit TransportBar(engine::Transport& transport);
    ~TransportBar() override;

    TransportBar(const TransportBar&) = delete;
    TransportBar& operator=(const TransportBar&) = delete;
    TransportBar(TransportBar&&) = delete;
    TransportBar& operator=(TransportBar&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void show_state();

    engine::Transport& transport_;
    juce::TextButton play_{"Play"};
    juce::TextButton stop_{"Stop"};
    juce::Label position_;
    juce::Label tempo_caption_;
    ValueSlider tempo_;
};

} // namespace evenflow::app
