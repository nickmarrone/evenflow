// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Presets (DEV-3 to DEV-5): the settings of one device, plugin, Stack or Modulator in files of
// the user's, for this Project or any other.
//
// A preset is a folder with the preset's name, in the folder of its kind. It has the document
// `preset.json` and the plugins' states in `state/`, as a Project has them (ADR 0008): the
// document is that of a small Project with nothing in it but what was saved. So what goes for
// a Project's document goes for it: the checks, the message for a newer one, and the
// migration of an older one (DEV-8).

#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/project.hpp>

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace evenflow::engine {

struct Preset {
    // Holds one track, with the device or Modulator and nothing else.
    Project content;
    std::variant<DeviceId, ModulatorId> what;
    // What the plugins in it start with, by their ids in `content`. Only the state each is
    // in: a preset has no A and B.
    std::map<DeviceId, PluginStates> states{};

    [[nodiscard]] const Device* device() const noexcept;
    [[nodiscard]] const Modulator* modulator() const noexcept;
};

// The preset of a device or a Modulator of `project` as it is now. `states` gives what each of
// its plugins has. Mappings that stay within it are in it; those from or to anything else are
// left out, and so is what it listens to (DEV-4). Throws std::out_of_range if it is not there,
// and std::invalid_argument for a device that has no presets (has_presets()).
[[nodiscard]] Preset make_preset(const Project& project, DeviceId device,
                                 const std::function<PluginStates(DeviceId)>& states);
[[nodiscard]] Preset make_preset(const Project& project, ModulatorId modulator);

// Built-in effects, plugins and Stacks have. The devices for CV, whose settings are about the
// cables of one studio, have not.
[[nodiscard]] bool has_presets(const Device& device) noexcept;

// The kind of thing a preset is for, as the name of the folder with its presets. Two devices
// can take each other's presets if this is the same.
[[nodiscard]] std::string preset_kind(const Device& device);
[[nodiscard]] std::string preset_kind(const Modulator& modulator);

// Why a preset cannot have this name, as the name of a folder on any system; empty if it can.
[[nodiscard]] std::string preset_name_refused(std::string_view name);

// Writes the preset as the folder `folder`, in place of one that is there: whole or not at
// all, as a Project is saved. Throws std::filesystem::filesystem_error or std::runtime_error.
void write_preset(const std::filesystem::path& folder, const Preset& preset);

// Reads the preset in `folder`. Throws ProjectFileError with a message for the user if it
// cannot be read or is no preset, one of a newer Evenflow included.
[[nodiscard]] Preset read_preset(const std::filesystem::path& folder);

struct PresetEntry {
    std::string name;
    std::filesystem::path folder;
    // Why it cannot be read; empty if it can (DEV-5).
    std::string unreadable;
};
// The presets of `kind` in the folder of all presets, by name. Never throws for what is in
// the folder; without one, there are none.
[[nodiscard]] std::vector<PresetEntry> presets_in(const std::filesystem::path& presets,
                                                  std::string_view kind);

} // namespace evenflow::engine
