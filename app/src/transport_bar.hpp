// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "value_slider.hpp"

#include <evenflow/app/project_session.hpp>

#include <evenflow/app/grid_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/performance_monitor.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/transport.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

namespace evenflow::app {

// The transport bar at the top of the window (UI-1, UI-2): play and stop,
// the position as bars.beats.ticks, and the tempo, which the user can type
// or drag (TR-4) unless it follows an incoming clock (SYNC-10), the Project's time signature (TR-5), the metronome: on or
// off, and its volume (TR-7), and the global launch quantization (TR-10,
// UI-2). It sends commands to the engine's transport and shows the state the
// audio thread reports. Without audio running, the transport does not move,
// so neither does the position. A new time signature goes to the Project and
// is handed to the engine at once.
//
// It also shows the dropout counter and CPU load (UI-2, RT-4).
//
// Edits of the tempo, the time signature and the launch quantization are undo
// steps (PRJ-30), and the bar shows what they are after an undo.
//
// The engine, the session (with its Project) and the Grid model must outlive
// the bar.
class TransportBar final : public juce::Component, private juce::Timer {
public:
    TransportBar(engine::Engine& engine, ProjectSession& session, GridModel& grid);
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
    ProjectSession& session_;
    engine::Project& project_;
    GridModel& grid_;
    engine::Transport& transport_;
    const engine::PerformanceMonitor& performance_;
    juce::TextButton play_{"Play"};
    juce::TextButton stop_{"Stop"};
    juce::TextButton stop_all_sound_{"Stop all sound"};
    juce::Label position_;
    juce::Label dropouts_;
    juce::Label cpu_;
    juce::Label tempo_caption_;
    ValueSlider tempo_;
    bool follows_clock_ = false; // as the tempo is shown
    juce::Label signature_caption_;
    ValueSlider numerator_;
    juce::Label over_;
    ChoiceBox denominator_;
    juce::ToggleButton metronome_{"Metronome"};
    ValueSlider metronome_volume_;
    juce::Label quantization_caption_;
    ChoiceBox quantization_;
    juce::ToggleButton next_actions_{"Next"};
    std::vector<engine::LaunchQuantization> quantizations_; // as the box lists them
};

} // namespace evenflow::app
