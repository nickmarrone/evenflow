// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>

#include <vector>

namespace evenflow::engine {

struct AutomationPoint {
    static constexpr double min_curve = -1.0;
    static constexpr double max_curve = 1.0;

    Tick tick = 0;
    // In the Destination's own units, as the ends of a Range mapping are
    // (ModulationAmount::minimum).
    double value = 0.0;
    // How the way to the next point is bent (AUT-3): 0 is straight.
    double curve = 0.0;
    // The value stays until the next point. One whose Destination has discrete values does so
    // in any case.
    bool hold = false;

    friend bool operator==(const AutomationPoint&, const AutomationPoint&) = default;
};

using AutomationPoints = std::vector<AutomationPoint>;

} // namespace evenflow::engine
