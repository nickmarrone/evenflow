// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>

namespace evenflow::engine {

// What a module makes: from 0 to 1, as an envelope does, or from -1 to +1.
enum class CvMakes { one_way, both_ways };

// Level and Bias of a module that makes something (MOD-20): from the inputs' travels and what
// it makes to volts. All of its way is all of the range (TOOL-43), whichever that is.
[[nodiscard]] inline double cv_levelled(double value, double level, double bias,
                                        const CvRange& range, CvMakes makes) noexcept EVENFLOW_REALTIME
{
    const double shifted = value * level + 2.0 * bias - 1.0;
    if (makes == CvMakes::one_way) {
        return range.low + std::clamp(shifted, 0.0, 1.0) * (range.high - range.low);
    }
    return 0.5 * (range.low + range.high)
           + 0.5 * std::clamp(shifted, -1.0, 1.0) * (range.high - range.low);
}

} // namespace evenflow::engine
