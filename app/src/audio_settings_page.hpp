// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "juce_audio_backend.hpp"

#include <evenflow/app/audio_settings.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace evenflow::app {

// The audio page of the settings window (UI-10): the device, sample rate and
// buffer size, the names and stereo pairs of the input and output channels
// (IO-3, IO-4), and the names of the MIDI output ports (TRK-12). It edits a copy of the settings and hands it to `on_apply` when
// the user presses Apply; it never opens a dialog, and says what is wrong in
// a line of its own text (device trouble goes to the status area).
class AudioSettingsPage final : public juce::Component {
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

    void resized() override;

private:
    class ChannelEditor;

    void show_devices();
    void fill_rates_and_buffers();
    void reset_to_defaults();
    void show_midi_outputs();

    std::vector<DeviceInfo> devices_;
    AudioSettings draft_;
    ApplyHandler on_apply_;

    juce::Label device_caption_{{}, "Device"};
    juce::ComboBox device_;
    juce::Label rate_caption_{{}, "Sample rate"};
    juce::ComboBox rate_;
    juce::Label buffer_caption_{{}, "Buffer size"};
    juce::ComboBox buffer_;
    juce::Label jack_note_;
    juce::Label midi_caption_{{}, "MIDI outputs"};
    juce::TextEditor midi_;
    juce::Viewport channels_view_;
    std::unique_ptr<ChannelEditor> editor_;
    juce::TextButton apply_{"Apply"};
    juce::TextButton reset_{"Reset to defaults"};
    juce::Label note_;
};

} // namespace evenflow::app
