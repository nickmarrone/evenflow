// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string_view>

namespace evenflow::engine {

// The Evenflow version this engine was built as, e.g. "0.1.0".
[[nodiscard]] std::string_view version() noexcept;

} // namespace evenflow::engine
