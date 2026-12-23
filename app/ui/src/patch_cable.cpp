// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/patch_cable.hpp>

#include <cmath>

namespace evenflow::app {

std::array<CablePoint, 4> hanging_cable(CablePoint from, CablePoint to, std::size_t number) noexcept
{
    const double across = to.x - from.x;
    const double down = to.y - from.y;
    // How far its middle is under the straight line between the plugs.
    const double sag = (20.0 + 0.2 * std::hypot(across, down))
                       * (1.0 + 0.05 * static_cast<double>(number % 4));
    // The curve's middle is half-way to the one point a parabola is drawn with.
    const CablePoint pull{from.x + across / 2.0, from.y + down / 2.0 + 2.0 * sag};
    const auto towards = [&pull](CablePoint end) {
        return CablePoint{end.x + (pull.x - end.x) * 2.0 / 3.0, end.y + (pull.y - end.y) * 2.0 / 3.0};
    };
    return {from, towards(from), towards(to), to};
}

} // namespace evenflow::app
