// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/follower.hpp>

#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace evenflow::engine {

void check_settings(const Follower& follower)
{
    const detail::SettingLimits limits([](std::string_view, const std::string& message) {
        throw std::invalid_argument("Project: " + message);
    });
    Follower::describe(follower, limits);
}

double follower_scaled(const Follower& follower, double level) noexcept EVENFLOW_REALTIME
{
    if (!(level > 0.0)) {
        return 0.0;
    }
    if (follower.scale == FollowerScale::linear) {
        return std::min(level, 1.0);
    }
    const double decibels = 20.0 * std::log10(level);
    const double span = follower.ceiling_db - follower.floor_db;
    if (!(span > 0.0)) {
        // A range turned round is a switch at its ceiling.
        return decibels >= follower.ceiling_db ? 1.0 : 0.0;
    }
    return std::clamp((decibels - follower.floor_db) / span, 0.0, 1.0);
}

} // namespace evenflow::engine
