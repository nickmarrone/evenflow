// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/version.hpp>

namespace evenflow::engine {

std::string_view version() noexcept
{
    return EVENFLOW_VERSION;
}

} // namespace evenflow::engine
