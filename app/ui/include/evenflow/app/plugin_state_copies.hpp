// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The state of the plugins in what is copied (PRJ-42). It is not in the document (PRJ-13),
// so it has to be carried to the copies beside the edit that makes them.

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/plugin_host.hpp>

#include <functional>
#include <vector>

namespace evenflow::app {

// What a copy of the plugin is to start with: both its states (DEV-1).
using PluginStateOf = std::function<engine::PluginStates(engine::DeviceId)>;

// The states of the plugins as they are now.
[[nodiscard]] PluginStateOf states_now(engine::PluginHost& plugins);

// Lets the plugins among `copies`, those in Stacks included, start as the originals are.
// Both lists hold the same devices in the same order. Call it within the edit, before the
// engine is handed the copies and loads them.
void start_copies(engine::PluginHost& plugins, const std::vector<engine::Device>& originals,
                  const std::vector<engine::Device>& copies, const PluginStateOf& state_of);

} // namespace evenflow::app
