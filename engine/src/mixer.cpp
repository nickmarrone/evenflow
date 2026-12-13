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

double volume_travel(double volume_db) noexcept
{
    if (std::isnan(volume_db)) {
        return 0.0;
    }
    if (volume_db >= MixerStrip::max_volume_db) {
        return 1.0;
    }
    return std::cbrt(db_to_gain(volume_db) / max_volume_gain);
}

double volume_db_at(double travel) noexcept
{
    return gain_to_db(volume_gain_at(travel));
}

} // namespace evenflow::engine
