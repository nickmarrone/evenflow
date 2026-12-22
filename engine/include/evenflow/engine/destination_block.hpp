// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>

#include <cstddef>

namespace evenflow::engine {

// A Destination's value over the block.
struct DestinationBlock {
    // One value for the whole block, `value`; or else one for each frame, `values`.
    bool steady = true;
    double value = 0.0;
    const double* values = nullptr;
    // The Amounts asked for more than the range holds, so it was clamped.
    bool clamped = false;
    // An Amount moved it in this block, or one that an edit took away was still
    // fading out; else the value is the control's alone.
    bool modulated = false;

    [[nodiscard]] double at(std::size_t frame) const noexcept EVENFLOW_REALTIME
    {
        return steady ? value : values[frame];
    }
};

} // namespace evenflow::engine
