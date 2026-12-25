// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/engine.hpp>

#include <string>
#include <vector>

namespace evenflow::app {

// The names of the MIDI ports and the hardware inputs that the audio device has now, which a
// Hardware Device is joined to (HWD-1, HWD-2).
struct HardwareThere {
    std::vector<std::string> midi_ports{};
    std::vector<std::string> inputs{};
};
[[nodiscard]] HardwareThere hardware_there(const engine::Engine& engine);

// What a Device is joined to and is not there (HWD-11), such as "MIDI port \"Synth\" is
// missing"; empty if all is there, or for a Device that is joined to nothing.
[[nodiscard]] std::string missing_cables(const engine::Device& device, const HardwareThere& there);

} // namespace evenflow::app
