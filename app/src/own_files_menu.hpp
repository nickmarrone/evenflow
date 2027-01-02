// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace evenflow::app {

// Presets, tunings or pitch tables of the user's, to rename or take away (DEV-10).
struct OwnFiles {
    juce::String title; // "Your Presets"; if empty, they are in the menu itself
    juce::String one;   // "Preset", as in "Rename Preset"
    std::vector<std::string> names;
    // Each returns why it did not work, or nothing.
    std::function<std::string(const std::string& from, const std::string& to)> rename;
    std::function<std::string(const std::string& name)> remove;
    juce::String remove_text = "Move to Trash";
};
// Adds a menu with each of them to the menu; nothing without any. `done` is told what there is to
// say, unless `owner` is gone by then.
void add_own_files(juce::PopupMenu& menu, juce::Component& owner, const OwnFiles& files,
                   const std::function<void(const std::string&)>& done);

[[nodiscard]] bool move_to_trash(const std::filesystem::path& file);

} // namespace evenflow::app
