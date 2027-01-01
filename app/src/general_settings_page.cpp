// SPDX-License-Identifier: AGPL-3.0-or-later

#include "general_settings_page.hpp"

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/grid_model.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace evenflow::app {

namespace {

// "30 seconds", "1 minute", "5 minutes".
juce::String interval_text(std::chrono::seconds interval)
{
    const auto count = interval.count();
    if (count < 60) {
        return juce::String(count) + " seconds";
    }
    return juce::String(count / 60) + (count == 60 ? " minute" : " minutes");
}

// Fills `box` with `choices`, worded by `text`, and selects `current`. The
// user's choice goes to `choose`.
template <class Choices, class Value, class Text, class Choose>
void offer(juce::ComboBox& box, const Choices& choices, const Value& current, Text text,
           Choose choose)
{
    int id = 1;
    for (const auto& choice : choices) {
        box.addItem(text(choice), id);
        if (choice == current) {
            box.setSelectedId(id, juce::dontSendNotification);
        }
        ++id;
    }
    box.onChange = [&box, choices, choose = std::move(choose)] {
        const int index = box.getSelectedItemIndex();
        if (index >= 0) {
            choose(choices[static_cast<std::size_t>(index)]);
        }
    };
}

} // namespace

GeneralSettingsPage::GeneralSettingsPage(const AppPreferences& current, ChangeHandler on_change)
    : preferences_(current), on_change_(std::move(on_change))
{
    offer(autosave_, autosave_interval_choices, preferences_.autosave_interval, interval_text,
          [this](std::chrono::seconds interval) {
              preferences_.autosave_interval = interval;
              on_change_(preferences_);
          });
    autosave_.setTooltip("How often a recovery copy of a Project with unsaved changes is written");

    offer(quantization_, launch_quantization_choices(), preferences_.default_launch_quantization,
          [](engine::LaunchQuantization quantization) {
              return juce::String(launch_quantization_name(quantization));
          },
          [this](engine::LaunchQuantization quantization) {
              preferences_.default_launch_quantization = quantization;
              on_change_(preferences_);
          });
    quantization_.setTooltip("What a new Project starts with; the open Project's is in the "
                             "transport bar");

    offer(stretch_, std::array{engine::StretchMode::high_quality, engine::StretchMode::repitch},
          preferences_.default_stretch_mode,
          [](engine::StretchMode mode) {
              return juce::String(stretch_mode_name(mode));
          },
          [this](engine::StretchMode mode) {
              preferences_.default_stretch_mode = mode;
              on_change_(preferences_);
          });

    offer(imports_, std::array{false, true}, preferences_.reference_media_in_place,
          [](bool reference) {
              return juce::String(reference ? "Reference in place" : "Copy into the Project");
          },
          [this](bool reference) {
              preferences_.reference_media_in_place = reference;
              on_change_(preferences_);
          });
    imports_.setTooltip("Where the audio files you import from now on are kept");

    offer(midi_files_, std::array{false, true}, preferences_.midi_files_as_mpe,
          [](bool mpe) { return juce::String(mpe ? "Read as MPE" : "Put together"); },
          [this](bool mpe) {
              preferences_.midi_files_as_mpe = mpe;
              on_change_(preferences_);
          });
    midi_files_.setTooltip("As MPE, the bend, pressure and slide of a channel are those of its "
                           "note alone");

    offer(from_disk_, from_disk_choices, preferences_.from_disk_if_longer_than,
          [](int seconds) {
              return seconds == 0 ? juce::String("Never from the disk")
                                  : "Longer than " + interval_text(std::chrono::seconds(seconds));
          },
          [this](int seconds) {
              preferences_.from_disk_if_longer_than = seconds;
              on_change_(preferences_);
          });
    from_disk_.setTooltip("Long files take no memory then; they sound the same. It holds for "
                          "files that are opened from now on");

    offer(next_scene_, std::array{false, true}, preferences_.select_next_scene,
          [](bool next) {
              return juce::String(next ? "Selects the next Scene" : "Leaves it selected");
          },
          [this](bool next) {
              preferences_.select_next_scene = next;
              on_change_(preferences_);
          });
    next_scene_.setTooltip("So that one key can step through the Scenes");

    autosave_.setTitle(autosave_caption_.getText());
    quantization_.setTitle(quantization_caption_.getText());
    stretch_.setTitle(stretch_caption_.getText());
    imports_.setTitle(imports_caption_.getText());
    midi_files_.setTitle(midi_files_caption_.getText());
    from_disk_.setTitle(from_disk_caption_.getText());
    next_scene_.setTitle(next_scene_caption_.getText());
    for (auto* child : std::initializer_list<juce::Component*>{
             &autosave_caption_, &autosave_, &quantization_caption_, &quantization_,
             &stretch_caption_, &stretch_, &imports_caption_, &imports_,
             &midi_files_caption_, &midi_files_,
             &from_disk_caption_, &from_disk_, &next_scene_caption_, &next_scene_}) {
        addAndMakeVisible(*child);
    }
}

void GeneralSettingsPage::resized()
{
    auto area = getLocalBounds().reduced(12);
    const auto row = [&area](juce::Label& caption, juce::Component& box) {
        auto line = area.removeFromTop(26);
        caption.setBounds(line.removeFromLeft(270));
        box.setBounds(line.removeFromLeft(220));
        area.removeFromTop(8);
    };
    row(autosave_caption_, autosave_);
    row(quantization_caption_, quantization_);
    row(stretch_caption_, stretch_);
    row(imports_caption_, imports_);
    row(midi_files_caption_, midi_files_);
    row(from_disk_caption_, from_disk_);
    row(next_scene_caption_, next_scene_);
}

} // namespace evenflow::app
