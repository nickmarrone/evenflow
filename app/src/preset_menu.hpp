// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/presets_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>

namespace evenflow::app {

// Says what went wrong, or nothing, and shows what changed.
using PresetDone = std::function<void(const std::string&)>;

// The menu of a card's "Presets" button (DEV-3, DEV-6), under `under`: the presets for the
// thing the card is for, which are loaded onto it, and saving it, as a preset or as the
// default. `owner` is the view that has `model` and `done`: when it goes, nothing is done.
void show_presets(juce::Component& under, juce::Component& owner, PresetsModel& model,
                  const PresetsModel::Subject& subject, PresetDone done);

// Adds the submenu "From Preset", with the presets of Instruments or of effects, if any.
void add_preset_menu(juce::PopupMenu& menu, juce::Component& owner, PresetsModel& model,
                     const ChainModel::Target& target, PresetsModel::Of which, PresetDone done);

} // namespace evenflow::app
