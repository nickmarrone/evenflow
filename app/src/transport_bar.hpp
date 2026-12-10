// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "value_slider.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/performance_monitor.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/transport.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// The transport bar at the top of the window (UI-1, UI-2): play and stop,
// the position as bars.beats.ticks, and the tempo, which the user can type
// or drag (TR-4), the Project's time signature (TR-5) and the metronome: on
// or off, and its volume (TR-7). It sends commands to the engine's transport
// and shows the state the audio thread reports. Without audio running, the
// transport does not move, so neither does the position. A new time signature
// goes to the Project and is handed to the engine at once.
//
// It also shows the dropout counter and CPU load (UI-2, RT-4).
//
// The engine and the Project must outlive the bar.
class TransportBar final : public juce::Component, private juce::Timer {
public:
    TransportBar(engine::Engine& engine, engine::Project& project);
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

    void change_time_signature();

    engine::Engine& engine_;
    engine::Project& project_;
    engine::Transport& transport_;
    const engine::PerformanceMonitor& performance_;
    juce::TextButton play_{"Play"};
    juce::TextButton stop_{"Stop"};
    juce::Label position_;
    juce::Label dropouts_;
    juce::Label cpu_;
    juce::Label tempo_caption_;
    ValueSlider tempo_;
    juce::Label signature_caption_;
    ValueSlider numerator_;
    juce::Label over_;
    juce::ComboBox denominator_;
    juce::ToggleButton metronome_{"Metronome"};
    ValueSlider metronome_volume_;
};

} // namespace evenflow::app
