// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/delay_line.hpp>
#include <evenflow/engine/mixer.hpp>

#include <vector>

namespace evenflow::engine {

// What a Device listens to (SIDE-1), as the graph hands it over for a block: a plugin
// of a chain, or an effect that comes with Evenflow. The buffers are filled before
// the chain plays (fill_sides()).
struct SideInput {
    std::vector<double> left;
    std::vector<double> right;
    GainRamp listening; // how much it is heard in place of the Device's output (SIDE-4)
    DelayLine<2> delay; // makes it as late as that output
};

} // namespace evenflow::engine
