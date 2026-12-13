// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <vector>

namespace evenflow::kernels {

// A filter that changes a signal's rate by `up` / `down`. Output n lies
// n * down / up into the input. There are only `up` places it can lie between two
// inputs, its phases, so the weights for each are worked out beforehand.
class RateFilter {
public:
    // Weights are for inputs from `reach` before the one at or before the output
    // to at least `reach` after it.
    RateFilter(std::size_t up, std::size_t down, std::size_t reach);

    [[nodiscard]] std::size_t up() const noexcept { return up_; }
    [[nodiscard]] std::size_t down() const noexcept { return down_; }
    [[nodiscard]] std::size_t reach() const noexcept { return reach_; }
    // The inputs each output is made from.
    [[nodiscard]] std::size_t taps() const noexcept { return taps_; }

    // The weight, for an output of `phase` / up after input i, of input
    // i - reach + tap. All are 0 at first.
    [[nodiscard]] float& weight(std::size_t phase, std::size_t tap) noexcept
    {
        return weights_[phase * taps_ + tap];
    }

    // Writes outputs 0 to `count`. `in` is input 0; from `reach` before it to
    // taps() after the last one an output lies at or after, all can be read.
    // Sums in double precision. Allocates nothing.
    void run(const float* in, float* out, std::size_t count) const noexcept;

private:
    std::size_t up_;
    std::size_t down_;
    std::size_t reach_;
    std::size_t taps_;
    std::vector<float> weights_;
};

} // namespace evenflow::kernels
