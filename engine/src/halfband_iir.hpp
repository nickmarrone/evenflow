// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// To twice the rate and back without a delay that counts, but with one that grows towards the
// highs: for sound that is played live.

#include <evenflow/engine/realtime.hpp>

#include "both_sides.hpp"

#include <array>

namespace evenflow::engine {

// Of one side, or of both at once (Both).
template <typename Sample>
class HalfbandIirOf {
public:
    // The two samples of one.
    [[nodiscard]] std::array<Sample, 2> up(Sample in) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Sample down(Sample first, Sample second) noexcept EVENFLOW_REALTIME;
    // Whether anything above this is left in it.
    [[nodiscard]] bool rings(double threshold) const noexcept EVENFLOW_REALTIME;
    void reset() noexcept EVENFLOW_REALTIME { *this = {}; }

private:
    std::array<Sample, 6> up_a0_{};
    std::array<Sample, 5> up_a1_{};
    std::array<Sample, 6> down_a0_{};
    std::array<Sample, 5> down_a1_{};
    Sample down_a1_previous_{};
};
using HalfbandIir = HalfbandIirOf<double>;

} // namespace evenflow::engine
