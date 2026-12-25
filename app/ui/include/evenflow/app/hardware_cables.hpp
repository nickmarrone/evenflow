// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <string>
#include <vector>

namespace evenflow::app {

// The names of the MIDI ports and the hardware inputs that the audio device has now, which a
// Hardware Device is joined to (HWD-1, HWD-2).
struct HardwareThere {
    std::vector<std::string> midi_ports{};
    std::vector<std::string> inputs{};
    std::vector<std::string> outputs{};
};
[[nodiscard]] HardwareThere hardware_there(const engine::Engine& engine);

// What a Device is joined to and is not there (HWD-11), such as "MIDI port \"Synth\" is
// missing"; empty if all is there, or for a Device that is joined to nothing.
[[nodiscard]] std::string missing_cables(const engine::Device& device, const HardwareThere& there);

// Who uses each of the hardware outputs, in their order, besides one Device: "Main",
// "Metronome", the name of a track, or a Hardware Effect; empty for one that is free (HWD-5).
[[nodiscard]] std::vector<std::string> output_users(const engine::Project& project,
                                                    const engine::Engine& engine,
                                                    engine::DeviceId besides);

// Which of its cables a Hardware Device shares with something else, as after a copy (HWD-12);
// empty if none.
[[nodiscard]] std::string shared_cables(const engine::Project& project,
                                        const engine::Engine& engine,
                                        const engine::EffectDevice& device);

} // namespace evenflow::app
