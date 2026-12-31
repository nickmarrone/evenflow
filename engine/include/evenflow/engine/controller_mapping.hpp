// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A controller mapping: a control on a MIDI input that moves something of Evenflow (MAP-1).

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace evenflow::engine {

// What a control sends (MAP-2).
enum class ControlKind : std::uint8_t {
    control_change,
    note,
    pitch_bend,
    channel_pressure,
    program_change,
};

// Which messages are the control's.
struct ControlMessages {
    ControlKind kind = ControlKind::control_change;
    // Of a control change, a note or a program change: which. The others have 0.
    std::uint8_t number = 0;
    // From 1, as the Project counts them; none for every channel.
    std::optional<std::uint8_t> channel{};

    // Where the message puts the control, from 0 to 1; none if it is not the control's. A
    // note is at its velocity while it is held, and at 0 once let go; a program change is at 1.
    [[nodiscard]] std::optional<double> position(const MidiMessage& message) const noexcept
        EVENFLOW_REALTIME;

    friend bool operator==(const ControlMessages&, const ControlMessages&) = default;
};

// Why a control of a port of this name cannot be mapped; none where it can.
[[nodiscard]] std::optional<std::string> refusal(const std::string& port,
                                                 const ControlMessages& control);

enum class ControllerMappingId : std::uint64_t {};

struct ControllerMapping {
    ControllerMappingId id{};
    // The input port's name. The mapping stays while the port is missing (MAP-4).
    std::string port;
    ControlMessages control{};
    ModulationDestination destination{};
    // Where the control's ends put the parameter, in the units of a Range mapping's ends
    // (ModulationAmount::minimum). The minimum may be above the maximum (MAP-5).
    double minimum = 0.0;
    double maximum = 0.0;
    // The message goes to the tracks as well (MAP-2).
    bool passes_on = false;

    friend bool operator==(const ControllerMapping&, const ControllerMapping&) = default;
};

} // namespace evenflow::engine
