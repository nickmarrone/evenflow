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
    case ControlKind::fine_control_change:
        break;
    }
    return std::nullopt;
}

ControlReader::Heard ControlReader::hear(const ControlMessages& control,
                                         const MidiMessage& message) noexcept EVENFLOW_REALTIME
{
    if (control.kind != ControlKind::fine_control_change) {
        const std::optional<double> position = control.position(message);
        return {.mine = position.has_value(), .position = position};
    }
    if (!message.is_channel_message() || !message.is_control_change()
        || (control.channel && message.channel() + 1 != *control.channel)) {
        return {};
    }
    if (message.data1 == control.number) {
        upper_ = message.data2;
        if (fine_) {
            waits_ = true; // or it would be up to a 128th too low until the other half comes
            waited_ = 0.0;
            return {.mine = true};
        }
        return {.mine = true, .position = message.data2 / 127.0};
    }
    if (message.data1 != control.number + 32) {
        return {};
    }
    fine_ = true;
    waits_ = false;
    if (!upper_) {
        return {.mine = true};
    }
    return {.mine = true, .position = (*upper_ * 128 + message.data2) / 16383.0};
}

std::optional<double> ControlReader::wait(double seconds) noexcept EVENFLOW_REALTIME
{
    if (!waits_) {
        return std::nullopt;
    }
    waited_ += seconds;
    if (waited_ < longest_wait) {
        return std::nullopt;
    }
    waits_ = false;
    return *upper_ * 128 / 16383.0;
}

std::optional<bool> ControlTrigger::pressed(const MidiMessage& message) const noexcept
    EVENFLOW_REALTIME
{
    const std::optional<double> position = control.position(message);
    if (!position) {
        return std::nullopt;
    }
    return control.kind == ControlKind::note ? *position > 0.0 : *position >= 0.5;
}

std::optional<std::string> refusal(const std::string& port, const ControlMessages& control)
{
    if (port.empty()) {
        return "a controller mapping needs the name of its port";
    }
    const bool numbered = control.kind == ControlKind::control_change
                          || control.kind == ControlKind::note
                          || control.kind == ControlKind::program_change;
    if (control.kind == ControlKind::fine_control_change && control.number > 31) {
        return "a control of 14 bits has a number from 0 to 31";
    }
    if (control.kind != ControlKind::fine_control_change
        && control.number > (numbered ? 127 : 0)) {
        return "a control's number is from 0 to 127, and 0 for a bend or a pressure";
    }
    if (control.channel && (*control.channel < 1 || *control.channel > 16)) {
        return "a control's channel is from 1 to 16";
    }
    return std::nullopt;
}

} // namespace evenflow::engine
