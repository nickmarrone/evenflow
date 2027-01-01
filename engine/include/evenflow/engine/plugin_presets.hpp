// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The presets that plugins keep in the places their formats define (BRW-9).

#include <evenflow/engine/plugin_scan.hpp>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine {

// ---- VST3: files that end in .vstpreset -----------------------------------------------------

// The folders in which VST3 has them, the user's own first. There need not be any.
[[nodiscard]] std::vector<std::filesystem::path>
standard_vst3_preset_folders(const ScanEnvironment& environment);

// All of them in the folders and what is in those, by path. Their heads say which plugin each is
// for, so none is loaded. One that is damaged is left out.
[[nodiscard]] std::vector<PluginPreset>
find_vst3_presets(std::span<const std::filesystem::path> folders,
                  const std::atomic<bool>* cancel = nullptr);

// ---- CLAP: what the plugin's file tells -----------------------------------------------------

struct PresetScan {
    std::vector<PluginPreset> presets; // empty when `failure` is set
    std::optional<ScanFailure> failure;
};
// Asks one plugin file for the presets it knows of, in a scanner's process, as
// scan_plugin_file() asks for its plugins (PLG-2). One that offers none is no failure.
[[nodiscard]] PresetScan ask_for_presets(const std::filesystem::path& file,
                                         const ScanOptions& options);

// ---- Loading --------------------------------------------------------------------------------

// The state that a plugin is to be given to load the preset, as PluginHost::state() has it.
// Throws std::runtime_error, with words for the user, if its file cannot be read.
//
// A CLAP plugin reads its presets itself, so for one this only says where it is, which the
// Sandbox then tells the plugin. What the plugin made of it is in its state from then on.
[[nodiscard]] std::string state_for(const PluginPreset& preset);

// Where a CLAP preset is, as state_for() writes it; nothing for any other state.
struct ClapPresetPlace {
    bool in_plugin = false;
    std::string file; // UTF-8
    std::string key;
};
[[nodiscard]] std::optional<ClapPresetPlace> clap_preset_place(std::string_view state);

} // namespace evenflow::engine
