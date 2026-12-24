// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace evenflow::engine {

// The corrections that put one voice's output, cable and oscillator in tune (TUN-8): what has
// to be added to the voltage that a pitch asks for at 1 V per octave. It belongs to the gear,
// so it is in the user's settings with the CV output it was made for, never in a Project
// (TUN-10, PRJ-5); a voice of the pitch and gate device names it.
struct PitchTable {
    struct Point {
        double volts = 0.0; // asked for
        double added = 0.0;
        friend bool operator==(const Point&, const Point&) = default;
    };
    // Fewer tell nothing of what is between them (TUN-12).
    static constexpr std::size_t least_points = 2;

    std::string name;
    std::vector<Point> points; // by rising voltage

    // Between two points in a straight line; beyond the first and the last, as there.
    [[nodiscard]] double added_at(double volts) const noexcept EVENFLOW_REALTIME
    {
        const auto after = std::upper_bound(
            points.begin(), points.end(), volts,
            [](double asked, const Point& point) { return asked < point.volts; });
        if (after == points.begin()) {
            return points.empty() ? 0.0 : points.front().added;
        }
        const Point& before = *(after - 1);
        if (after == points.end()) {
            return before.added;
        }
        const double way = (volts - before.volts) / (after->volts - before.volts);
        return before.added + way * (after->added - before.added);
    }

    friend bool operator==(const PitchTable&, const PitchTable&) = default;
};

// Whether a table can be used: with a name, and enough points of finite, rising voltages.
[[nodiscard]] inline bool is_valid(const PitchTable& table) noexcept
{
    if (table.name.empty() || table.points.size() < PitchTable::least_points) {
        return false;
    }
    for (std::size_t n = 0; n < table.points.size(); ++n) {
        const PitchTable::Point& point = table.points[n];
        if (!std::isfinite(point.volts) || !std::isfinite(point.added)
            || (n > 0 && !(point.volts > table.points[n - 1].volts))) {
            return false;
        }
    }
    return true;
}

} // namespace evenflow::engine
