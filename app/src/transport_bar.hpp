// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "transport_buttons.hpp"
#include "typing.hpp"
#include "value_slider.hpp"

#include <evenflow/app/controller_map_model.hpp>
#include <evenflow/app/tempo_sync_model.hpp>
#include <evenflow/app/window_frame.hpp>
#include <evenflow/app/project_session.hpp>

#include <evenflow/app/grid_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/transport.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace evenflow::app {

// The transport bar at the top of the window (UI-56): the menus, Record, Play, Stop and Stop all
// sound, the position as bar.beat.sixteenth, the tempo, which the user can type, drag or
// step with the wheel (TR-4) unless it follows an incoming clock (SYNC-10), the
// Project's time signature (TR-5), the global launch quantization (TR-10), the
// metronome: on or off, and its volume (TR-7), and Next Actions. It sends commands to
// the engine's transport and shows the state the audio thread reports. Without audio
// running, the transport does not move, so neither does the position. A new time
// signature goes to the Project and is handed to the engine at once.
//
// Edits of the tempo, the time signature and the launch quantization are undo
// steps (PRJ-30), and the bar shows what they are after an undo.
//
// The engine, the session (with its Project), the Grid model and the menus must
// outlive the bar.
class TransportBar final : public juce::Component, private juce::Timer {
public:
    TransportBar(engine::Engine& engine, ProjectSession& session, GridModel& grid,
                 juce::MenuBarModel& menu);
    ~TransportBar() override;

    TransportBar(const TransportBar&) = delete;
    TransportBar& operator=(const TransportBar&) = delete;
    TransportBar(TransportBar&&) = delete;
    TransportBar& operator=(TransportBar&&) = delete;

    // Patch view and its cables (UI-94), at the right; the window keeps the choices.
    struct Patch {
        bool on = false;
        bool all = false;  // the cables of every Source, not only of the selected one
        int opacity = 60;  // in percent
        friend bool operator==(const Patch&, const Patch&) = default;
    };
    void show_patch(const Patch& patch);
    // Perform or Build (UI-51), at the right too.
    void show_layout(WindowLayout layout);
    std::function<void(WindowLayout)> on_layout;
    // The tag of the selected Source; empty if none is.
    void show_selected(const juce::String& tag);
    std::function<void(const Patch&)> on_patch;
    // The model must outlive the bar. `picked` hears what a click on a command's button gave.
    void map_with(ControllerMapModel& controllers, std::function<void(const std::string&)> picked);
    std::function<void()> on_map_controllers; // the switch was clicked
    // *Tempo sync* (UI-167), which the model must outlive the bar for.
    void share_tempo(TempoSyncModel& sync);
    // The button of Record's menu was clicked; its place, for the menu; whether that is open.
    std::function<void()> on_record_menu;
    [[nodiscard]] juce::Rectangle<int> record_bounds() const
    {
        return record_.getBounds().getUnion(record_menu_.getBounds());
    }
    void show_record_menu(bool open)
    {
        record_menu_.setToggleState(open, juce::dontSendNotification);
    }

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void show_state();

    void change_time_signature();
    void change_patch(Patch patch);

    engine::Engine& engine_;
    ProjectSession& session_;
    engine::Project& project_;
    GridModel& grid_;
    engine::Transport& transport_;
    juce::MenuBarComponent menus_;
    RecordButton record_{"Record"};
    RecordMenuButton record_menu_;
    KeepButton keep_;
    PlayButton play_{"Play"};
    StopButton stop_{"Stop"};
    StopAllSoundButton stop_all_sound_{"Stop all sound"};
    // A double-click or Return types a position to go to (UI-124).
    class PositionField final : public TypingLabel {
    public:
        PositionField();
        bool keyPressed(const juce::KeyPress& key) override;
    };
    PositionField position_;
    ValueSlider tempo_;
    juce::Label clock_;          // over the tempo's unit, while it is a clock's
    juce::TextButton release_tempo_{"Release"}; // both of them held against the song
    juce::TextButton release_signature_{"Release"};
    bool song_drives_ = false; // the tempo
    bool follows_clock_ = false; // as the tempo is shown
    TempoSyncModel* sync_ = nullptr;
    juce::Label sync_caption_{{}, "Tempo sync"};
    juce::TextButton sync_button_;
    juce::Label signature_caption_{{}, "Signature"};
    ValueSlider numerator_;
    juce::Label over_;
    ChoiceBox denominator_;
    juce::Label quantization_caption_{{}, "Launch"};
    ChoiceBox quantization_;
    juce::Label metronome_caption_{{}, "Metronome"};
    OnOffButton metronome_{"Metronome"};
    ValueSlider metronome_volume_;
    juce::Label next_actions_caption_{{}, "Next Actions"};
    OnOffButton next_actions_{"Next Actions"};
    juce::TextButton perform_{"Perform"};
    juce::TextButton build_{"Build"};
    LockButton lock_;
    MapControllersButton map_controllers_;
    // Over the buttons of commands, while controllers are mapped.
    struct MappedCommand {
        CommandId command{};
        juce::Component* over = nullptr;
        MapButton map;
    };
    std::vector<std::unique_ptr<MappedCommand>> mapped_commands_;
    ControllerMapModel* controllers_ = nullptr;
    Patch patch_;
    PatchViewButton patch_view_;
    juce::Label cables_caption_{{}, "Cables"};
    juce::TextButton cables_of_selected_;
    juce::TextButton cables_of_all_{"All"};
    ValueSlider cable_opacity_;
    std::vector<engine::LaunchQuantization> quantizations_; // as the box lists them
};

} // namespace evenflow::app
