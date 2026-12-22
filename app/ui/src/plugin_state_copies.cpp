// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_state_copies.hpp>

#include <evenflow/engine/plugin_host.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>
#include <variant>

namespace evenflow::app {

PluginStateOf states_now(engine::PluginHost& plugins)
{
    return [&plugins](engine::DeviceId device) { return plugins.state_to_copy(device); };
}

void start_copies(engine::PluginHost& plugins, const std::vector<engine::Device>& originals,
                  const std::vector<engine::Device>& copies, const PluginStateOf& state_of)
{
    const auto ids_in = [](const std::vector<engine::Device>& devices) {
        std::vector<engine::DeviceId> ids;
        engine::for_each_device(devices, [&ids](const engine::Device& device) {
            if (const auto* const plugin = std::get_if<engine::PluginDevice>(&device)) {
                ids.push_back(plugin->id);
            }
        });
        return ids;
    };
    const std::vector<engine::DeviceId> from = ids_in(originals);
    const std::vector<engine::DeviceId> to = ids_in(copies);
    for (std::size_t n = 0; n < std::min(from.size(), to.size()); ++n) {
        if (std::optional<std::string> state = state_of(from[n])) {
            plugins.start_with(to[n], *std::move(state));
        }
    }
}

} // namespace evenflow::app
