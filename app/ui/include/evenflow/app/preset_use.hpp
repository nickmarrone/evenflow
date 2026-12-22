// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Giving a device what a preset holds, with the states of the plugins in it, which are not in
// the document. For within an edit, before the engine is handed what it made.

#include <evenflow/engine/preset.hpp>

#include <functional>
#include <optional>
#include <string>

namespace evenflow::app {

// The user's default for things of a kind (preset_kind()), if there is one that can be read.
using DefaultPreset = std::function<std::optional<engine::Preset>(const std::string&)>;

// What the preset has for the plugins in it.
[[nodiscard]] std::function<engine::PluginStates(engine::DeviceId)> states_in(
    const engine::Preset& preset);

// Replaces the settings of a built-in effect or a Stack. Throws what
// Project::replace_settings() throws.
void replace_with(engine::Project& project, engine::PluginHost& plugins, engine::DeviceId device,
                  const engine::Preset& preset);
// The same for a device just added, plugins too: both its states are the preset's.
void start_with_preset(engine::Project& project, engine::PluginHost& plugins,
                       engine::DeviceId device, const engine::Preset& preset);

} // namespace evenflow::app
