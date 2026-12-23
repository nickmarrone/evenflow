// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>

namespace evenflow::app {

struct CablePoint {
    double x = 0.0;
    double y = 0.0; // downwards
};

// How a patch cable hangs from its two plugs under its own weight (UI-95): the further
// apart they are, the lower. A parabola, which that is close to, as a cubic curve from the
// first point to the last. Cables beside each other hang a little differently, by `number`,
// so that they do not lie over one another.
[[nodiscard]] std::array<CablePoint, 4> hanging_cable(CablePoint from, CablePoint to,
                                                      std::size_t number = 0) noexcept;

} // namespace evenflow::app
