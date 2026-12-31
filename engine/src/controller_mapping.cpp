// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/controller_mapping.hpp>

namespace evenflow::engine {

std::optional<double> ControlMessages::position(const MidiMessage& message) const noexcept
    EVENFLOW_REALTIME
{
    if (!message.is_channel_message() || (channel && message.channel() + 1 != *channel)) {
        return std::nullopt;
    }
    const bool this_one = message.data1 == number;
    switch (kind) {
    case ControlKind::control_change:
        if (message.is_control_change() && this_one) {
            return message.data2 / 127.0;
        }
        break;
    case ControlKind::note:
        if (message.is_note_on() && this_one) {
            return message.data2 / 127.0; // with velocity 0 it lets go
        }
        if (message.is_note_off() && this_one) {
            return 0.0;
        }
        break;
    case ControlKind::pitch_bend:
        if (message.is_pitch_bend()) {
            return 0.5 * (message.bend() + 1.0);
        }
        break;
    case ControlKind::channel_pressure:
        if (message.is_channel_pressure()) {
            return message.data1 / 127.0;
        }
        break;
    case ControlKind::program_change:
        if (message.is_program_change() && this_one) {
            return 1.0;
        }
        break;
    }
    return std::nullopt;
}

std::optional<std::string> refusal(const std::string& port, const ControlMessages& control)
{
    if (port.empty()) {
        return "a controller mapping needs the name of its port";
    }
    const bool numbered = control.kind == ControlKind::control_change
                          || control.kind == ControlKind::note
                          || control.kind == ControlKind::program_change;
    if (control.number > (numbered ? 127 : 0)) {
        return "a control's number is from 0 to 127, and 0 for a bend or a pressure";
    }
    if (control.channel && (*control.channel < 1 || *control.channel > 16)) {
        return "a control's channel is from 1 to 16";
    }
    return std::nullopt;
}

} // namespace evenflow::engine
