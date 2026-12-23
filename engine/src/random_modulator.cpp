// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/random_modulator.hpp>

#include "setting_limits.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

namespace evenflow::engine {

void check_settings(const RandomModulator& random)
{
    detail::check_for_project(random);
}

} // namespace evenflow::engine
