// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/preset_use.hpp>

#include <evenflow/app/plugin_state_copies.hpp>

#include <variant>

namespace evenflow::app {

std::function<engine::PluginStates(engine::DeviceId)> states_in(const engine::Preset& preset)
{
    return [&preset](engine::DeviceId device) {
        const auto found = preset.states.find(device);
        return found != preset.states.end() ? found->second : engine::PluginStates{};
    };
}

void replace_with(engine::Project& project, engine::PluginHost& plugins, engine::DeviceId device,
                  const engine::Preset& preset)
{
    project.replace_settings(device, preset.content, std::get<engine::DeviceId>(preset.what));
    const engine::Device& now = *project.track_with(device)->device(device);
    if (std::holds_alternative<engine::StackDevice>(now)) {
        start_copies(plugins, {*preset.device()}, {now}, states_in(preset));
    }
}

void start_with_preset(engine::Project& project, engine::PluginHost& plugins,
                       engine::DeviceId device, const engine::Preset& preset)
{
    replace_with(project, plugins, device, preset);
    const engine::Track& track = *project.track_with(device);
    if (track.device<engine::EffectDevice>(device) != nullptr) {
        project.change_device<engine::EffectDevice>(
            track.id, device, [](engine::EffectDevice& effect) { effect.other.clear(); });
    } else if (track.device<engine::PluginDevice>(device) != nullptr) {
        plugins.start_with(device, states_in(preset)(std::get<engine::DeviceId>(preset.what)));
    }
}

} // namespace evenflow::app
