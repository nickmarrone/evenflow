// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/hardware_cables.hpp>

#include <algorithm>
#include <optional>
#include <variant>

namespace evenflow::app {

HardwareThere hardware_there(const engine::Engine& engine)
{
    HardwareThere there;
    for (const engine::MidiOutputPort& port : engine.midi_outputs()) {
        there.midi_ports.push_back(port.name);
    }
    for (const engine::HardwareInput& input : engine.hardware_inputs()) {
        there.inputs.push_back(input.name);
    }
    return there;
}

std::string missing_cables(const engine::Device& device, const HardwareThere& there)
{
    std::string missing;
    const auto look = [&missing](const std::optional<std::string>& name, const char* what,
                                 const std::vector<std::string>& among) {
        if (name && std::ranges::find(among, *name) == among.end()) {
            missing += (missing.empty() ? "" : ", ") + std::string(what) + " \"" + *name
                       + "\" is missing";
        }
    };
    if (const auto* const effect = std::get_if<engine::EffectDevice>(&device)) {
        look(effect->cables.midi_port, "MIDI port", there.midi_ports);
        look(effect->cables.input, "input", there.inputs);
    } else if (const auto* const gates = std::get_if<engine::PitchGateDevice>(&device)) {
        look(gates->audio_input, "input", there.inputs);
    }
    return missing;
}

} // namespace evenflow::app
