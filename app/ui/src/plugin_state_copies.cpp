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
    return [&plugins](engine::DeviceId device) { return plugins.states_to_copy(device); };
}

void start_copies(engine::PluginHost& plugins, const std::vector<engine::Device>& originals,
                  const std::vector<engine::Device>& copies, const PluginStateOf& state_of)
{
    const auto ids_in = [](const std::vector<engine::Device>& devices) {
        std::vector<const engine::PluginDevice*> found;
        engine::for_each_device(devices, [&found](const engine::Device& device) {
            if (const auto* const plugin = std::get_if<engine::PluginDevice>(&device)) {
                found.push_back(plugin);
            }
        });
        return found;
    };
    const std::vector<const engine::PluginDevice*> from = ids_in(originals);
    const std::vector<const engine::PluginDevice*> to = ids_in(copies);
    for (std::size_t n = 0; n < std::min(from.size(), to.size()); ++n) {
        if (engine::PluginStates states = state_of(from[n]->id); states.present || states.other) {
            plugins.start_with(to[n]->id, std::move(states), to[n]->in_b);
        }
    }
}

} // namespace evenflow::app
