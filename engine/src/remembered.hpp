// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>

#include <limits>

namespace evenflow::engine {

// What a costly function gave for what it was last asked. Most settings stay as they are from
// frame to frame, and so does what follows from them.
class Remembered {
public:
    template <typename Function>
    [[nodiscard]] double of(double asked, const Function& function) noexcept EVENFLOW_REALTIME
    {
        if (!(asked == asked_)) { // never NaN's
            asked_ = asked;
            given_ = function(asked);
        }
        return given_;
    }

private:
    double asked_ = std::numeric_limits<double>::quiet_NaN();
    double given_ = 0.0;
};

} // namespace evenflow::engine
