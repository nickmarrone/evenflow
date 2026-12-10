// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/meter_model.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace evenflow::app {

void MeterModel::move(Channel& channel, Hold& hold, double peak, double rms,
                      double seconds) noexcept
{
    const double fall = fall_db_per_second * std::max(seconds, 0.0);
    const double peak_db = engine::level_to_db(peak);
    channel.rms_db = engine::level_to_db(rms);

    // The bar jumps up to a new peak and otherwise falls.
    channel.peak_db = std::max(peak_db, channel.peak_db - fall);

    // The marker stays at the highest peak for hold_seconds. After that it
    // falls, but never below the bar.
    if (peak_db >= channel.hold_db) {
        channel.hold_db = peak_db;
        hold.held_for = 0.0;
    } else {
        hold.held_for += seconds;
        if (hold.held_for > hold_seconds) {
            // Only the time past the hold counts towards the fall.
            const double falling = std::min(hold.held_for - hold_seconds, seconds);
            channel.hold_db = std::max(channel.peak_db, channel.hold_db - fall_db_per_second * falling);
        }
    }
    // Below the scale's floor a bar is as good as silent.
    constexpr double silence = -std::numeric_limits<double>::infinity();
    if (channel.peak_db < floor_db) {
        channel.peak_db = silence;
    }
    if (channel.hold_db < floor_db) {
        channel.hold_db = silence;
    }
}

void MeterModel::update(const engine::LevelReading& reading, double seconds) noexcept
{
    move(view_.left, left_hold_, reading.peak_left, reading.rms_left, seconds);
    move(view_.right, right_hold_, reading.peak_right, reading.rms_right, seconds);
    if (reading.peak_left > 1.0 || reading.peak_right > 1.0) {
        view_.clipped = true;
    }
}

double MeterModel::fraction(double db) noexcept
{
    if (!(db > floor_db)) { // also -infinity and NaN
        return 0.0;
    }
    return std::min((db - floor_db) / (ceiling_db - floor_db), 1.0);
}

} // namespace evenflow::app
