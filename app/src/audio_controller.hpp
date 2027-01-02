// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "audio_settings_page.hpp"

#include <evenflow/app/audio_session.hpp>
#include <evenflow/app/audio_settings.hpp>
#include <evenflow/app/midi_port_settings.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/engine/engine.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace evenflow::app {

// Runs the app's audio: loads the user's audio settings, opens JACK or, with
// no JACK server, ALSA (IO-1), makes the settings window's audio page (UI-10)
// and applies changes while playing (IO-5). Trouble goes to the status, never a dialog
// (UI-22). The engine and the status must outlive it.
class AudioController final : private juce::Timer {
public:
    AudioController(engine::Engine& engine, StatusModel& status, std::string client_name);
    ~AudioController() override;

    AudioController(const AudioController&) = delete;
    AudioController& operator=(const AudioController&) = delete;
    AudioController(AudioController&&) = delete;
    AudioController& operator=(AudioController&&) = delete;

    // What the user chose for each MIDI port: which inputs the MIDI Tracks
    // hear, which outputs send clock (SYNC-4), and their offsets (SYNC-3). Call it before start() and when it changes.
    void set_midi_port_settings(const MidiPortSettings& settings);
    // What the buttons of controllers trigger (MAP-9).
    void set_control_triggers(std::vector<engine::ControlTrigger> triggers);

    // Reads the settings file and opens the audio.
    void start();
    // Stops the audio and releases the engine.
    void stop() noexcept;

    // The audio page for the settings window: it shows and changes this
    // controller's settings, so it must not outlive it. One at a time.
    [[nodiscard]] std::unique_ptr<AudioSettingsPage> make_settings_page();

    // The settings the audio runs on: its CV outputs and MIDI ports are what a
    // track's chain can send to.
    [[nodiscard]] const AudioSettings& settings() const noexcept { return settings_; }

    // How late what comes in on these of the device's channels is after the outputs (LAT-6).
    [[nodiscard]] std::uint64_t round_trip_frames(const std::vector<std::uint32_t>& inputs) const;

    // The CV inputs are no clock source any more (SYNC-23).
    void stop_following_clock();

    // Keeps pitch tables with the CV outputs they were made for (TUN-10).
    void keep_pitch_tables(const std::vector<std::pair<std::string, engine::PitchTable>>& tables);
    // Renames one, or takes it away without a name (DEV-10). Returns why not, or nothing.
    std::string change_pitch_table(const std::string& output, const std::string& table,
                                   const std::optional<std::string>& name);

    // How late what goes out leaves the device; 0 without one.
    [[nodiscard]] std::uint64_t output_latency_frames() const;

    // One line on what the audio is running on, or why it is not.
    [[nodiscard]] juce::String status_line() const;
    // The same in a few words, for the status bar: why there is none is a problem of its own.
    [[nodiscard]] juce::String runs_on() const;
    // Called when status_line() changes.
    std::function<void()> on_status_changed;
    // Called when the user has just chosen a cue output, where there was none (CUE-1).
    std::function<void()> on_cue_output;

private:
    void apply(const AudioSettings& chosen);
    void save_settings();
    // The calibration of a CV output of the running device (CV-3).
    void hold_cv(const std::string& output, std::optional<double> volts);
    void calibrated(const std::string& output, const engine::CvCalibration& calibration);
    // The latency correction of the running device, at its rate and buffer size (LAT-7).
    void corrected(double ms);
    void note(const SessionOutcome& outcome);

    // Hands the CV outputs the settings mark to the engine (CV-1, CV-2), the
    // MIDI ports (TRK-10, TRK-12) and the render thread count
    // (RT-3).
    void apply_engine_settings(const AudioSettings& settings);

    // The Outboards with the round trip as the device has it now, which other JACK clients
    // can change (LAT-10).
    [[nodiscard]] std::vector<engine::HardwareInput>
    timed_inputs(const AudioSettings& settings) const;
    void follow_round_trip();
    void timerCallback() override { follow_round_trip(); }

    engine::Engine& engine_;
    StatusModel& status_;
    juce::File settings_file_;
    AudioSession session_;
    AudioSettings settings_;
    MidiPortSettings midi_port_settings_;
    std::vector<engine::ControlTrigger> triggers_;
    juce::String status_line_ = "Audio not started";
    juce::String runs_on_ = "No audio";
    juce::Component::SafePointer<AudioSettingsPage> page_; // the settings window's
};

} // namespace evenflow::app
