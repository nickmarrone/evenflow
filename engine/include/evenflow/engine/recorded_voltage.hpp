// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// From what a VoltageTape told to the points of a Lane or of a clip's curve (REC-40, REC-42).

#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/voltage_tape.hpp>

#include <span>
#include <variant>
#include <vector>

namespace evenflow::engine {

struct RecordedVoltage {
    // The clips that the track of this Clip Modulation plays, as a curve for it, which puts the
    // same volts out.
    struct IntoClips {
        ModulatorId source{};
        friend bool operator==(const IntoClips&, const IntoClips&) = default;
    };
    // Or the Lane of the Destination, whose tape it then is. What moved that by a cable goes: the
    // Lane does the same from then on.
    using Into = std::variant<ModulationDestination, IntoClips>;

    Into into{};
    std::vector<TapedPoint> points{}; // in order

    friend bool operator==(const RecordedVoltage&, const RecordedVoltage&) = default;
};

// A corner of a line over ticks; two at one tick are a jump.
struct VoltagePoint {
    Tick tick = 0;
    double value = 0.0;
    friend bool operator==(const VoltagePoint&, const VoltagePoint&) = default;
};

// Without the corners that make little difference: nowhere is the line further than `tolerance`
// from where it was. The first and the last stay, and both sides of every jump that is larger.
// There are no more than two at one tick. In one go, however many there are.
[[nodiscard]] std::vector<VoltagePoint> thinned(std::span<const VoltagePoint> points,
                                                double tolerance);

} // namespace evenflow::engine
