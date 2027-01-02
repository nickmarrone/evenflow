// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/hardware_cables.hpp>
#include <evenflow/app/find.hpp>

#include <algorithm>
#include <optional>
#include <variant>

namespace evenflow::app {

HardwareThere hardware_there(const engine::Engine& engine)
{
    HardwareThere there;
    for (const engine::MidiOutputPort& port : engine.connections().midi_outputs) {
        there.midi_ports.push_back(port.name);
    }
    for (const engine::HardwareInput& input : engine.connections().hardware_inputs) {
        there.inputs.push_back(input.name);
    }
    for (const engine::HardwareOutput& output : engine.connections().hardware_outputs) {
        there.outputs.push_back(output.name);
    }
    return there;
}

namespace {

// Calls `visit` with each Hardware Device of the Project but one, and with the track it is on.
template <typename Visit>
void for_each_other_hardware(const engine::Project& project, engine::DeviceId besides,
                             const Visit& visit)
{
    const auto look_on = [&](const engine::Track& track) {
        engine::for_each_device(track.devices, [&](const engine::Device& device) {
            const auto* const effect = std::get_if<engine::EffectDevice>(&device);
            if (effect != nullptr && effect->id != besides
                && engine::effect_type(effect->effect).hardware) {
                visit(*effect, track);
            }
        });
    };
    for (const engine::Track& track : project.tracks()) {
        look_on(track);
    }
    look_on(project.main());
}

} // namespace

std::vector<std::string> output_users(const engine::Project& project,
                                      const engine::Engine& engine, engine::DeviceId besides)
{
    const std::vector<engine::HardwareOutput>& outputs = engine.connections().hardware_outputs;
    std::vector<std::string> users(outputs.size());
    // Two outputs may have a channel in common: a pair, and one side of it.
    const auto uses = [&](std::uint32_t channel, const std::string& name) {
        for (std::size_t n = 0; n < outputs.size(); ++n) {
            if (users[n].empty() && (outputs[n].left == channel || outputs[n].right == channel)) {
                users[n] = name;
            }
        }
    };
    const auto uses_output = [&](const std::string& output, const std::string& name) {
        const auto found = std::ranges::find(outputs, output, &engine::HardwareOutput::name);
        if (found != outputs.end()) {
            uses(found->left, name);
            if (found->right) {
                uses(*found->right, name);
            }
        }
    };
    const engine::MainOutputs main = engine.connections().main;
    uses(main.left, "Main");
    uses(main.right, "Main");
    if (const std::int32_t click = engine.metronome().output(); click >= 0) {
        uses(static_cast<std::uint32_t>(click), "Metronome");
    }
    for (const engine::Track& track : project.tracks()) {
        if (track.audio_output.kind == engine::AudioOutput::Kind::hardware) {
            uses_output(track.audio_output.hardware, track.name);
        }
    }
    for_each_other_hardware(project, besides,
                            [&](const engine::EffectDevice& other, const engine::Track& track) {
                                if (other.cables.output) {
                                    uses_output(*other.cables.output,
                                                "Hardware Effect on " + track.name);
                                }
                            });
    return users;
}

std::string shared_cables(const engine::Project& project, const engine::Engine& engine,
                          const engine::EffectDevice& device)
{
    std::string shared;
    const auto tell = [&shared](const std::string& what, const std::string& by) {
        shared += (shared.empty() ? "" : ", ") + what + " is also used by " + by;
    };
    if (device.cables.output) {
        const std::vector<engine::HardwareOutput>& outputs = engine.connections().hardware_outputs;
        const auto found =
            std::ranges::find(outputs, *device.cables.output, &engine::HardwareOutput::name);
        if (found != outputs.end()) {
            const std::string by =
                output_users(project, engine,
                             device.id)[static_cast<std::size_t>(found - outputs.begin())];
            if (!by.empty()) {
                tell(*device.cables.output, by);
            }
        }
    }
    bool port_told = false;
    bool input_told = false;
    for_each_other_hardware(
        project, device.id, [&](const engine::EffectDevice& other, const engine::Track& track) {
            const std::string by =
                device_name(engine::Device(other)) + " on " + track.name;
            if (!port_told && device.cables.midi_port
                && other.cables.midi_port == device.cables.midi_port
                && other.cables.channel == device.cables.channel) {
                port_told = true;
                tell(*device.cables.midi_port + " channel "
                         + std::to_string(device.cables.channel),
                     by);
            }
            if (!input_told && device.cables.input && other.cables.input == device.cables.input) {
                input_told = true;
                tell(*device.cables.input, by);
            }
        });
    return shared;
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
        look(effect->cables.output, "output", there.outputs);
        look(effect->cables.input, "input", there.inputs);
    } else if (const auto* const gates = std::get_if<engine::PitchGateDevice>(&device)) {
        look(gates->audio_input, "input", there.inputs);
    }
    return missing;
}

} // namespace evenflow::app
