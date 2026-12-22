// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/random_modulator.hpp>

#include "setting_limits.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

namespace evenflow::engine {

void check_settings(const RandomModulator& random)
{
    const detail::SettingLimits limits([](std::string_view, const std::string& message) {
        throw std::invalid_argument("Project: " + message);
    });
    RandomModulator::describe(random, limits);
}

} // namespace evenflow::engine
