// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/app_preferences.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace evenflow::app {

// The general page of the settings window (UI-10): how often a Project is
// autosaved (PRJ-20), the launch quantization a new Project starts with
// (TR-10), the Stretch mode new clips start in (AUD-31) and where imported
// files are kept (AUD-2). Each choice is handed to `on_change` with the others
// as soon as it is made; there is nothing to apply.
class GeneralSettingsPage final : public juce::Component {
public:
    using ChangeHandler = std::function<void(const AppPreferences&)>;

    GeneralSettingsPage(const AppPreferences& current, ChangeHandler on_change);

    void resized() override;

private:
    AppPreferences preferences_;
    ChangeHandler on_change_;

    juce::Label autosave_caption_{{}, "Autosave every"};
    juce::ComboBox autosave_;
    juce::Label quantization_caption_{{}, "Launch quantization of a new Project"};
    juce::ComboBox quantization_;
    juce::Label stretch_caption_{{}, "Stretch mode of new clips"};
    juce::ComboBox stretch_;
    juce::Label imports_caption_{{}, "Imported files"};
    juce::ComboBox imports_;
    juce::Label midi_files_caption_{{}, "MIDI files with several channels"};
    juce::ComboBox midi_files_;
    juce::Label from_disk_caption_{{}, "Sound played from the disk"};
    juce::ComboBox from_disk_;
    juce::Label next_scene_caption_{{}, "Launching the selected Scene"};
    juce::ComboBox next_scene_;
};

} // namespace evenflow::app
