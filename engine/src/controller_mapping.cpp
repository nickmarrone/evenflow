// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/controller_mapping.hpp>

#include <algorithm>
#include <cmath>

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

bool ControlMessages::can_start_with(std::size_t data) const noexcept
{
    switch (kind) {
    case ControlKind::control_change:
    case ControlKind::note:
    case ControlKind::program_change: return data == number;
    case ControlKind::fine_control_change: return data == number || data == number + 32U;
    case ControlKind::pitch_bend:
    case ControlKind::channel_pressure: break; // it is a part of the value
    }
    return true;
}

std::vector<MidiMessage> messages_at(const ControlMessages& control, double position)
{
    const auto channel = static_cast<std::uint8_t>(control.channel.value_or(1) - 1);
    const double inside = std::clamp(position, 0.0, 1.0);
    const auto of = [inside](int most) { return static_cast<int>(std::lround(inside * most)); };
    const auto seven = static_cast<std::uint8_t>(of(127));
    switch (control.kind) {
    case ControlKind::control_change:
        return {MidiMessage::control_change(channel, control.number, seven)};
    case ControlKind::note: return {MidiMessage::note_on(channel, control.number, seven)};
    case ControlKind::pitch_bend: return {MidiMessage::pitch_bend(channel, of(16'383))};
    case ControlKind::channel_pressure: return {MidiMessage::channel_pressure(channel, seven)};
    case ControlKind::program_change: return {};
    case ControlKind::fine_control_change: {
        const int fine = of(16'383);
        const auto lower = static_cast<std::uint8_t>(control.number + 32);
        return {MidiMessage::control_change(channel, control.number,
                                            static_cast<std::uint8_t>(fine / 128)),
                MidiMessage::control_change(channel, lower,
                                            static_cast<std::uint8_t>(fine % 128))};
    }
    }
    return {};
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

int PadMapping::row_step() const noexcept EVENFLOW_REALTIME
{
    return down > 1 ? (last - control.number - (across - 1)) / (down - 1) : 0;
}

ControlMessages PadMapping::control_of(std::size_t pad) const noexcept
{
    ControlMessages one = control;
    const int place = static_cast<int>(pad);
    one.number =
        static_cast<std::uint8_t>(control.number + place / across * row_step() + place % across);
    return one;
}

std::optional<PadMapping::Hit> PadMapping::hit(const MidiMessage& message) const noexcept
    EVENFLOW_REALTIME
{
    const int step = row_step();
    for (int row = 0; row < down; ++row) {
        const int along = message.data1 - (control.number + row * step);
        if (along < 0 || along >= across) {
            continue;
        }
        ControlMessages pad = control;
        pad.number = message.data1;
        const std::optional<double> position = pad.position(message);
        if (!position) {
            return std::nullopt;
        }
        const bool note = control.kind == ControlKind::note;
        const bool pressed = note ? *position > 0.0 : *position >= 0.5;
        return Hit{.pad = static_cast<std::size_t>(row * across + along),
                   .down = pressed,
                   .velocity = note && pressed ? *position : 1.0};
    }
    return std::nullopt;
}

std::optional<std::string> refusal(const SwitchMapping& mapping)
{
    if (mapping.control.kind == ControlKind::fine_control_change) {
        return "a control of 14 bits is no button";
    }
    if (mapping.follows && mapping.target.kind == SwitchTarget::Kind::stop) {
        return "a track is stopped by a press, and not for as long as it is held";
    }
    return refusal(mapping.port, mapping.control);
}

std::optional<std::string> refusal(const PadMapping& mapping)
{
    if (auto refused = refusal(mapping.port, mapping.control)) {
        return refused;
    }
    if (mapping.control.kind != ControlKind::note
        && mapping.control.kind != ControlKind::control_change
        && mapping.control.kind != ControlKind::program_change) {
        return "a pad sends a note, a control change or a program change";
    }
    if (mapping.across < 1 || mapping.across > 128 || mapping.down < 1 || mapping.down > 128
        || mapping.last > 127) {
        return "a block has from 1 to 128 pads";
    }
    if (!mapping.track && mapping.across != 1) {
        return "Scenes are below each other, so the pads for them are too";
    }
    // From the first pad to the last there are as many rows as asked for, evenly apart, and
    // none has a pad of another.
    const int rest = mapping.last - mapping.control.number - (mapping.across - 1);
    const int step = mapping.row_step();
    if (rest != step * (mapping.down - 1)
        || (mapping.down > 1 && step < mapping.across && -step < mapping.across)
        || mapping.control.number + mapping.across - 1 > 127
        || mapping.last - (mapping.across - 1) < 0) {
        return "the first and the last pad do not go with a block of that size";
    }
    return std::nullopt;
}

} // namespace evenflow::engine
