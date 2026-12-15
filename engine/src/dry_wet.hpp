// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Mix (FX-4): blends the dry input with the effect's wet output, one frame at a
// time so that a moving Mix makes no step. At 0 % the dry sample is returned
// unchanged and at 100 % the wet sample, bit for bit.
//
// Effects that have latency delay their dry copy themselves before calling this
// (only the compressor that looks ahead has any; FX-7).

#include <evenflow/engine/realtime.hpp>

namespace evenflow::engine {

[[nodiscard]] inline constexpr double dry_wet_blend(double dry, double wet,
                                                    double mix) noexcept EVENFLOW_REALTIME
{
    if (mix <= 0.0) {
        return dry;
    }
    if (mix >= 1.0) {
        return wet;
    }
    return (1.0 - mix) * dry + mix * wet;
}

} // namespace evenflow::engine
