// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/envelope.hpp>

#include "setting_limits.hpp"

namespace evenflow::engine {

void check_settings(const Envelope& envelope)
{
    detail::check_for_project(envelope);
}

} // namespace evenflow::engine
