// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/level_meter.hpp>

#include <limits>

namespace evenflow::app {

// What one meter shows (MIX-5), without any widgets: the readings the engine
// publishes become a bar that rises at once and falls at a steady rate, a peak
// marker that holds for a while, the RMS, and a clip indicator. The view polls
// the engine at its own rate and passes the time since the last poll, so the
// ballistics do not depend on how often it does.
//
// The display values (proposed; the spec leaves them open):
//  - the bar (peak_db) rises to a new peak at once and falls at
//    fall_db_per_second;
//  - the marker (hold_db) stays at the highest peak for hold_seconds, then
//    falls at the same rate, never below the bar;
//  - the clip indicator (SIG-2) lights when a sample is above 0 dBFS and stays
//    until reset_clip(); a level of exactly 0 dBFS is not clipping;
//  - the scale runs from floor_db to ceiling_db, which is above 0 so that
//    levels over 0 dBFS show as such, and are not cut off at the top.
//
// UI thread only.
class MeterModel {
public:
    static constexpr double floor_db = -60.0;
    static constexpr double ceiling_db = 12.0;
    static constexpr double fall_db_per_second = 20.0;
    static constexpr double hold_seconds = 2.0;

    // One channel, in decibels (-infinity for silence).
    struct Channel {
        double peak_db = -std::numeric_limits<double>::infinity(); // the bar
        double hold_db = -std::numeric_limits<double>::infinity(); // the marker
        double rms_db = -std::numeric_limits<double>::infinity();
    };

    struct View {
        Channel left;
        Channel right;
        bool clipped = false; // a level above 0 dBFS, since the last reset_clip()
    };

    // Takes a reading from the engine (peaks since the previous reading) and
    // moves the display on by `seconds` since the previous update.
    void update(const engine::LevelReading& reading, double seconds) noexcept;
    // Clears the clip indicator.
    void reset_clip() noexcept { view_.clipped = false; }

    [[nodiscard]] const View& view() const noexcept { return view_; }

    // Where a level in dB sits on the scale: 0 at floor_db and below (and for
    // -infinity), 1 at ceiling_db and above.
    [[nodiscard]] static double fraction(double db) noexcept;

private:
    struct Hold {
        double held_for = 0.0; // seconds the marker has stayed
    };

    static void move(Channel& channel, Hold& hold, double peak, double rms, double seconds) noexcept;

    View view_;
    Hold left_hold_;
    Hold right_hold_;
};

} // namespace evenflow::app
