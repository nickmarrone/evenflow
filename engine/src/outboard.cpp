// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/outboard.hpp>

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/hardware_outputs.hpp>

#include <algorithm>
#include <optional>
#include <set>
#include <stdexcept>
#include <variant>

namespace evenflow::engine {

const Outboard* outboard_of(const Device& device, std::span<const Outboard> outboards,
                            std::span<const CvOutput> cv_outputs,
                            std::span<const HardwareOutput> outputs) noexcept
{
    const auto* const effect = std::get_if<EffectDevice>(&device);
    const auto* const gates = std::get_if<PitchGateDevice>(&device);
    const auto plays = [&](const Outboard& outboard) {
        const auto has = [&](const std::optional<std::string>& name) {
            return name && std::ranges::any_of(cv_outputs, [&](const CvOutput& output) {
                       return output.name == *name
                              && std::ranges::count(outboard.outputs, output.channel) > 0;
                   });
        };
        const auto belongs = [&outboard](std::uint32_t channel) {
            return std::ranges::count(outboard.outputs, channel) > 0;
        };
        if (effect != nullptr && effect->cables.output) {
            return std::ranges::any_of(outputs, [&](const HardwareOutput& output) {
                return output.name == *effect->cables.output
                       && (belongs(output.left) || (output.right && belongs(*output.right)));
            });
        }
        return (effect != nullptr && effect->cables.midi_port
                && std::ranges::count(outboard.midi_outputs, *effect->cables.midi_port) > 0)
               || (gates != nullptr
                   && std::ranges::any_of(gates->voices, [&](const PitchGateVoiceOutputs& voice) {
                          return has(voice.pitch) || has(voice.gate);
                      }));
    };
    const auto found = std::ranges::find_if(outboards, plays);
    return found != outboards.end() ? &*found : nullptr;
}

void check_outboards(std::span<const Outboard> outboards, std::int64_t max_trip,
                     const char* where)
{
    const auto check = [where](bool holds, const char* what) {
        if (!holds) {
            throw std::invalid_argument(std::string(where) + ": " + what);
        }
    };
    std::set<std::string> names;
    std::set<std::uint32_t> outputs;
    std::set<std::string> ports;
    std::set<std::uint32_t> inputs;
    for (const Outboard& each : outboards) {
        check(!each.name.empty() && names.insert(each.name).second,
              "an Outboard has a name of its own");
        for (const std::uint32_t output : each.outputs) {
            check(outputs.insert(output).second, "an output is in one Outboard");
        }
        for (const std::string& port : each.midi_outputs) {
            check(ports.insert(port).second, "a MIDI port is in one Outboard");
        }
        for (const std::uint32_t input : each.inputs) {
            check(inputs.insert(input).second, "an input is in one Outboard");
        }
        check(each.trip_frames >= 0 && each.trip_frames <= max_trip,
              "what an Outboard takes is within limits");
    }
}

} // namespace evenflow::engine
