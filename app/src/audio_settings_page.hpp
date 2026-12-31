// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "juce_audio_backend.hpp"
#include "round_trip_window.hpp"

#include <evenflow/app/audio_settings.hpp>
#include <evenflow/app/output_latency.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The audio page of the settings window (UI-10): the device, sample rate and
// buffer size, the names and stereo pairs of the input and output channels
// (IO-3, IO-4), the outputs Main and the metronome go to (TRK-13, TR-7), the CV
// outputs and their calibration (CV-1 to CV-3), the Hardware CV ins (CV-36, CV-38), and the
// names of the MIDI output ports (TRK-12), and how many threads render (RT-3).
// It shows how late the sound is heard (LAT-3). It edits a copy of the settings
// and hands it to `on_apply` when the user presses Apply; it never opens a
// dialog, and says what is wrong in a line of its own text (device trouble
// goes to the status bar).
class AudioSettingsPage final : public juce::Component, private juce::Timer {
public:
    using ApplyHandler = std::function<void(const AudioSettings&)>;

    AudioSettingsPage(std::vector<DeviceInfo> devices, const AudioSettings& current,
                      ApplyHandler on_apply);
    ~AudioSettingsPage() override;

    AudioSettingsPage(const AudioSettingsPage&) = delete;
    AudioSettingsPage& operator=(const AudioSettingsPage&) = delete;
    AudioSettingsPage(AudioSettingsPage&&) = delete;
    AudioSettingsPage& operator=(AudioSettingsPage&&) = delete;

    // A line under the buttons, such as what the audio is running on.
    void set_note(const juce::String& note);

    // The settings the audio is now running on: only their CV outputs can be
    // calibrated.
    void set_applied(const AudioSettings& applied);
    // Ends a calibration the user has not finished.
    void stop_calibrating();

    // Holds a CV output at a voltage, or with nothing ends the hold (CV-3).
    std::function<void(const std::string& output, std::optional<double> volts)> on_hold_cv;
    // The user calibrated a CV output of the applied settings' device. It
    // needs no Apply.
    std::function<void(const std::string& output, const engine::CvCalibration&)> on_calibrated;
    // The same of a Hardware CV in (CV-36), and what stands at an input channel now, as a part of
    // full scale.
    std::function<void(const std::string& input, const engine::CvCalibration&)>
        on_input_calibrated;
    std::function<double(std::uint32_t channel)> on_read_input;
    // The level of an input channel since it was last asked for, linear, and whether it has
    // clipped until that is cleared (IO-8).
    struct InputLevel {
        double peak = 0.0;
        bool clipped = false;
    };
    std::function<InputLevel(std::uint32_t channel)> on_read_level;
    std::function<void(std::uint32_t channel)> on_clear_clip;

    // Tells how late the sound is heard, or nothing while no audio is open
    // (LAT-3). Asked regularly while the page is showing: plugins and JACK
    // connections change it.
    std::function<std::optional<OutputLatency>()> on_ask_latency;

    // The same of the way out and back in (LAT-6).
    std::function<std::optional<RoundTrip>()> on_ask_round_trip;
    // The user typed a correction for the rate and buffer size the audio runs at, or
    // measured it (LAT-7). It needs no Apply.
    std::function<void(double ms)> on_corrected;
    // Makes what measures it.
    std::function<std::unique_ptr<RoundTripFlow>()> on_measure_round_trip;

    // How far back Keep what was played reaches, in minutes, and how many bytes a minute takes
    // of what is armed (REC-38, REC-39). It needs no Apply.
    void show_kept(int minutes, std::function<std::size_t(int minutes)> bytes);
    std::function<void(int minutes)> on_kept_minutes;

    void resized() override;

private:
    void show_kept_bytes();
    void timerCallback() override;
    class ChannelEditor;

    void show_devices();
    void fill_rates_and_buffers();
    void show_render_threads();
    void reset_to_defaults();
    // A field that edits a list of port names, separated by commas.
    void add_port_names(juce::Label& caption, juce::TextEditor& field,
                        std::vector<std::string> AudioSettings::*names,
                        const juce::String& tooltip);
    void show_midi_ports();
    void show_latency();
    void take_correction();
    void measure_round_trip();
    // The choices for Main's and the metronome's outputs, which follow the
    // channels' names, pairs and CV marks.
    void show_outputs();

    std::vector<DeviceInfo> devices_;
    AudioSettings draft_;
    AudioSettings applied_;
    ApplyHandler on_apply_;

    juce::Label device_caption_{{}, "Device"};
    juce::ComboBox device_;
    juce::Label rate_caption_{{}, "Sample rate"};
    juce::ComboBox rate_;
    juce::Label buffer_caption_{{}, "Buffer size"};
    juce::ComboBox buffer_;
    juce::Label jack_note_;
    juce::Label latency_caption_{{}, "Output latency"};
    juce::Label latency_;
    juce::Label round_trip_caption_{{}, "Round trip"};
    juce::Label round_trip_;
    juce::Label correction_caption_{{}, "Correction"};
    juce::TextEditor correction_;
    juce::Label correction_unit_{{}, "ms"};
    juce::TextButton measure_{"Measure round trip..."};
    // Space plays from the main window only: it would break the measurement off.
    struct NoKeys final : juce::KeyListener {
        bool keyPressed(const juce::KeyPress&, juce::Component*) override { return false; }
    };
    NoKeys no_keys_; // outlives measuring_
    std::unique_ptr<RoundTripWindow> measuring_;
    juce::Label midi_outputs_caption_{{}, "MIDI outputs"};
    juce::TextEditor midi_outputs_;
    juce::Label midi_inputs_caption_{{}, "MIDI inputs"};
    juce::TextEditor midi_inputs_;
    juce::Label threads_caption_{{}, "Render threads"};
    juce::ComboBox threads_;
    juce::Label kept_caption_{{}, "Keep played"};
    juce::ComboBox kept_;
    juce::Label kept_bytes_;
    std::function<std::size_t(int)> bytes_kept_;
    juce::Label main_output_caption_{{}, "Main output"};
    juce::ComboBox main_output_;
    juce::Label metronome_output_caption_{{}, "Metronome"};
    juce::ComboBox metronome_output_;
    juce::Label cue_output_caption_{{}, "Cue output"};
    juce::ComboBox cue_output_;
    juce::Viewport channels_view_;
    std::unique_ptr<ChannelEditor> editor_;
    juce::TextButton apply_{"Apply"};
    juce::TextButton reset_{"Reset to defaults"};
    juce::Label note_;
};

} // namespace evenflow::app
