// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a plugin's state file holds (PRJ-13): the plugin's own opaque bytes, and
// nothing else unless the engine keeps values that the plugin does not know.
//
// A parameter that modulation moves by its value (PLG-23) is saved by the plugin
// as wherever the modulation had it at that moment. The values the user set are
// then written before the plugin's bytes, and put back when the state is loaded.

#include <evenflow/engine/plugin_parameters.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine {

struct PluginState {
    // The plugin's own.
    std::string bytes;
    std::vector<ParameterValue> values{};
};

[[nodiscard]] std::string write_plugin_state(const PluginState& state);
// Nothing if it begins as one with values does but is cut short or makes no sense.
[[nodiscard]] std::optional<PluginState> read_plugin_state(std::string_view file);

} // namespace evenflow::engine
