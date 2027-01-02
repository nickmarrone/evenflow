// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What controllers are told, so that their pads light up and their faders and rings go along
// (MAP-13, MAP-14).

#include <evenflow/app/command_mappings.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/midi_port_settings.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// An output with Remote on is told of the mappings of the input that has its name; and if no
// input has, of those of all, for the ports of a JACK client have names of their own.
//
// UI thread only.
class ControllerAnswers {
public:
    explicit ControllerAnswers(engine::Engine& engine) : engine_(engine) {}

    // Sends what has changed since the last call, and all of it to a port that is new, or has
    // Remote on now, and to all of a device that was started anew. To be called at most 50 times
    // a second, as often as a control may be told something.
    void send(const engine::Project& project, const GridModel& grid,
              const CommandMappings& commands, const std::function<bool(CommandId)>& is_on,
              const std::function<bool(const engine::SwitchTarget&)>& is_switched,
              const MidiPortSettings& settings);

private:
    // Which control it is, as a message has it, and what it was told last.
    using Control = std::pair<std::uint8_t, std::uint8_t>;
    struct Value {
        engine::MidiMessage message{};
        bool pad = false;
    };
    using Told = std::map<Control, Value>;

    engine::Engine& engine_;
    std::map<std::string, Told> told_; // by the output's name
    std::uint32_t device_ = 0;         // Engine::times_prepared()
};

} // namespace evenflow::app
