// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Mix (FX-4): blends the dry input with what an effect makes of it, out =
// (1 - m) * dry + m * wet. m moves sample by sample. The dry signal is kept a
// copy of (and delayed by the effect's latency, where it has any) so that the
// two sides stay in time. With no latency there is no delay at all; at m = 0
// the output is the input bit for bit.

#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace evenflow::engine {

class DryWet {
public:
    // `max_latency_frames` is the longest delay of the dry signal the effect
    // can have, at its rate; the delay line is made here, on the UI thread.
    explicit DryWet(std::size_t max_latency_frames = 0)
        : left_(max_latency_frames + 1, 0.0), right_(max_latency_frames + 1, 0.0),
          capacity_(max_latency_frames + 1)
    {
    }

    // Forgets what the dry delay line held (SIG-5).
    void reset() noexcept EVENFLOW_REALTIME
    {
        std::fill(left_.begin(), left_.end(), 0.0);
        std::fill(right_.begin(), right_.end(), 0.0);
        place_ = 0;
    }

    struct Dry {
        double left = 0.0;
        double right = 0.0;
    };

    // Puts one frame of the dry signal in, and gives the dry frame that is
    // `latency_frames` behind it, the one to blend with the wet frame now.
    [[nodiscard]] Dry put(double left, double right,
                          std::size_t latency_frames = 0) noexcept EVENFLOW_REALTIME
    {
        left_[place_] = left;
        right_[place_] = right;
        const std::size_t back = std::min(latency_frames, capacity_ - 1);
        const std::size_t at = place_ >= back ? place_ - back : place_ + capacity_ - back;
        const Dry dry{.left = left_[at], .right = right_[at]};
        place_ = place_ + 1 == capacity_ ? 0 : place_ + 1;
        return dry;
    }

    // The blend for one frame, m in 0..1. At either end it returns that side
    // exactly, and at 0 the dry input bit for bit.
    [[nodiscard]] static double blend(double dry, double wet,
                                      double mix) noexcept EVENFLOW_REALTIME
    {
        if (!(mix > 0.0)) {
            return dry;
        }
        if (mix >= 1.0) {
            return wet;
        }
        return (1.0 - mix) * dry + mix * wet;
    }

private:
    std::vector<double> left_;
    std::vector<double> right_;
    std::size_t capacity_;
    std::size_t place_ = 0;
};

} // namespace evenflow::engine
