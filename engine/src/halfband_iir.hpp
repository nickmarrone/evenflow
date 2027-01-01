// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// To twice the rate and back without a delay that counts, but with one that grows towards the
// highs: for sound that is played live.

#include <evenflow/engine/realtime.hpp>

#include <array>

namespace evenflow::engine {

class HalfbandIir {
public:
    // The two samples of one.
    [[nodiscard]] std::array<double, 2> up(double in) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double down(double first, double second) noexcept EVENFLOW_REALTIME;
    // Whether anything above this is left in it.
    [[nodiscard]] bool rings(double threshold) const noexcept EVENFLOW_REALTIME;
    void reset() noexcept EVENFLOW_REALTIME { *this = {}; }

private:
    std::array<double, 6> up_a0_{};
    std::array<double, 5> up_a1_{};
    std::array<double, 6> down_a0_{};
    std::array<double, 5> down_a1_{};
    double down_a1_previous_ = 0.0;
};

} // namespace evenflow::engine
