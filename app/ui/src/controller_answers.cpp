// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/controller_answers.hpp>

#include <algorithm>
#include <optional>
#include <utility>

namespace evenflow::app {

namespace {

std::uint8_t answer_for(GridModel::PadState state, const PadAnswers& answers)
{
    switch (state) {
    case GridModel::PadState::empty: return answers.empty;
    case GridModel::PadState::filled: return answers.filled;
    case GridModel::PadState::waiting: return answers.waiting;
    case GridModel::PadState::playing: return answers.playing;
    case GridModel::PadState::recording: return answers.recording;
    }
    return answers.empty;
}

} // namespace

void ControllerAnswers::send(const engine::Project& project, const GridModel& grid,
                             const CommandMappings& commands,
                             const std::function<bool(CommandId)>& is_on,
                             const std::function<bool(const engine::SwitchTarget&)>& is_switched,
                             const MidiPortSettings& settings)
{
    const engine::DeviceConnections& device = engine_.connections();
    if (std::exchange(device_, engine_.times_prepared()) != engine_.times_prepared()) {
        told_.clear();
    }
    const auto is_remote = [&](const std::string& name) {
        return settings.choice(PortDirection::output, name).remote
               && std::ranges::find(device.midi_outputs, name, &engine::MidiOutputPort::name)
                      != device.midi_outputs.end();
    };
    std::erase_if(told_, [&](const auto& port) { return !is_remote(port.first); });
    for (const engine::MidiOutputPort& output : device.midi_outputs) {
        if (!is_remote(output.name)) {
            continue;
        }
        const PadAnswers answers = settings.choice(PortDirection::output, output.name).answers;
        const bool has_input =
            std::ranges::find(device.midi_inputs, output.name, &engine::MidiInputPort::name)
            != device.midi_inputs.end();
        const auto is_for = [&](const std::string& input) {
            return !has_input || input == output.name;
        };
        Told& told = told_[output.name];
        Told now;
        // Of two for one control the first counts, so that it does not go to and fro.
        const auto add = [&now](const engine::MidiMessage& message, bool pad) {
            const bool numbered = !message.is_pitch_bend() && !message.is_channel_pressure();
            now.try_emplace({message.status, numbered ? message.data1 : std::uint8_t{0}},
                            Value{message, pad});
        };
        for (const engine::PadMapping& mapping : project.pad_mappings()) {
            if (!mapping.answers || !is_for(mapping.port)) {
                continue;
            }
            const auto states = grid.pad_states(mapping);
            for (std::size_t pad = 0; pad < states.size(); ++pad) {
                const std::uint8_t value =
                    answer_for(states[pad].value_or(GridModel::PadState::empty), answers);
                for (const engine::MidiMessage& message :
                     engine::messages_at(mapping.control_of(pad), value / 127.0)) {
                    add(message, true);
                }
            }
        }
        for (const CommandMappings::Entry& entry : commands.entries()) {
            const CommandMapping& mapping = entry.mapping;
            if (is_for(mapping.port) && find_command_of(mapping.command)->has_state) {
                for (const engine::MidiMessage& message :
                     engine::messages_at(mapping.control, is_on(mapping.command) ? 1.0 : 0.0)) {
                    add(message, false);
                }
            }
        }
        for (const engine::SwitchMapping& mapping : project.switch_mappings()) {
            if (mapping.answers && is_for(mapping.port)
                && mapping.target.kind != engine::SwitchTarget::Kind::stop) {
                for (const engine::MidiMessage& message :
                     engine::messages_at(mapping.control, is_switched(mapping.target) ? 1.0 : 0.0)) {
                    add(message, false);
                }
            }
        }
        for (const engine::ControllerMapping& mapping : project.controller_mappings()) {
            const auto place = mapping.answers && is_for(mapping.port)
                                   ? engine_.controllers().place(mapping.id)
                                   : std::nullopt;
            if (!place) {
                continue;
            }
            // While it is moved it says where it is, and it is where it said last.
            const std::optional<double> at = place->moves ? place->heard : place->stands;
            for (const engine::MidiMessage& message :
                 at ? engine::messages_at(mapping.control, *at)
                    : std::vector<engine::MidiMessage>()) {
                if (place->moves) {
                    told[{message.status, message.is_pitch_bend() ? std::uint8_t{0}
                                                                  : message.data1}] = {message,
                                                                                       false};
                }
                add(message, false);
            }
        }
        // A pad that is none any more goes dark.
        for (const auto& [control, last] : told) {
            if (last.pad && !now.contains(control)) {
                engine::MidiMessage dark = last.message;
                dark.data2 = answers.empty;
                now.emplace(control, Value{dark, false});
            }
        }
        for (const auto& [control, value] : now) {
            const auto last = told.find(control);
            if ((last == told.end() || last->second.message != value.message)
                && !engine_.answer(output.name, value.message)) {
                return; // the rest finds room with the next call
            }
            told[control] = value;
        }
    }
}

} // namespace evenflow::app
