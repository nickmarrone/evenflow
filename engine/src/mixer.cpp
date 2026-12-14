// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/mixer.hpp>

#include <cmath>

namespace evenflow::engine {

double db_to_gain(double db) noexcept
{
    // pow(10, -inf) is exactly 0 and pow(10, 0) exactly 1.
    return std::pow(10.0, db / 20.0);
}

double gain_to_db(double gain) noexcept
{
    return 20.0 * std::log10(gain);
}

double volume_travel(double volume_db, double top) noexcept
{
    const double part = db_to_gain(volume_db) / top;
    if (std::isnan(part)) {
        return 0.0;
    }
    return part >= 1.0 ? 1.0 : std::cbrt(part);
}

double volume_db_at(double travel, double top) noexcept
{
    return gain_to_db(volume_gain_at(travel, top));
}

} // namespace evenflow::engine
