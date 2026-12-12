// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "status_area.hpp"
#include "tool_window.hpp"

#include <evenflow/app/audio_session.hpp>
#include <evenflow/app/audio_settings.hpp>
#include <evenflow/engine/engine.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace evenflow::app {

class AudioSettingsPage;

// Runs the app's audio: loads the user's audio settings, opens JACK or, with
// no JACK server, ALSA (IO-1), shows the settings page (UI-10) and applies
// changes while playing (IO-5). Trouble goes to the status area, never a
// dialog (UI-22).
class AudioController {
public:
    AudioController(engine::Engine& engine, std::string client_name);
    ~AudioController();

    AudioController(const AudioController&) = delete;
    AudioController& operator=(const AudioController&) = delete;
    AudioController(AudioController&&) = delete;
    AudioController& operator=(AudioController&&) = delete;

    // Reads the settings file and opens the audio.
    void start();
    // Stops the audio and releases the engine.
    void stop() noexcept;

    // Where trouble is shown. Anything that happened before it was set (the
    // start) is reported now. The area must outlive the controller's use of it:
    // call with nullptr before destroying it.
    void set_status_area(StatusArea* area);

    // The window with the audio settings page, brought forward (made on first
    // use). It passes the keys it does not use to `keys`.
    void show_settings(juce::KeyListener& keys);

    // The settings the audio runs on: its CV outputs and MIDI ports are what a
    // track's chain can send to.
    [[nodiscard]] const AudioSettings& settings() const noexcept { return settings_; }

    // One line on what the audio is running on, or why it is not.
    [[nodiscard]] juce::String status_line() const;
    // Called when status_line() changes.
    std::function<void()> on_status_changed;

private:
    void apply(const AudioSettings& settings);
    void save_settings();
    // The calibration of a CV output of the running device (CV-3).
    void hold_cv(const std::string& output, std::optional<double> volts);
    void calibrated(const std::string& output, const engine::CvCalibration& calibration);
    void note(const SessionOutcome& outcome);
    void report_pending();

    // Hands the CV outputs the settings mark to the engine (CV-1, CV-2), the
    // names of the MIDI output ports (TRK-12) and the render thread count
    // (RT-3).
    void apply_engine_settings(const AudioSettings& settings);

    engine::Engine& engine_;
    juce::File settings_file_;
    AudioSession session_;
    AudioSettings settings_;
    StatusArea* status_ = nullptr;
    // Trouble found while no status area was there to show it.
    std::optional<std::string> pending_trouble_;
    juce::String status_line_ = "Audio not started";
    std::unique_ptr<ToolWindow<AudioSettingsPage>> window_;
};

} // namespace evenflow::app
