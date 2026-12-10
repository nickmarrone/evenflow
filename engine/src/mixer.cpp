// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/mixer.hpp>

#include <cmath>
#include <numbers>

namespace evenflow::engine {

double db_to_gain(double db) noexcept
{
    // pow(10, -inf) is exactly 0 and pow(10, 0) exactly 1.
    return std::pow(10.0, db / 20.0);
}

PanGains pan_gains(double pan) noexcept
{
    if (std::isnan(pan) || pan == 0.0) {
        return {};
    }
    // The ends are exact, so a hard-panned track is silent on the far side.
    if (pan <= MixerStrip::min_pan) {
        return {.left = std::numbers::sqrt2, .right = 0.0};
    }
    if (pan >= MixerStrip::max_pan) {
        return {.left = 0.0, .right = std::numbers::sqrt2};
    }
    const double angle = (pan + 1.0) * std::numbers::pi / 4.0;
    return {.left = std::numbers::sqrt2 * std::cos(angle),
            .right = std::numbers::sqrt2 * std::sin(angle)};
}

} // namespace evenflow::engine
