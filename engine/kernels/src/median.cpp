// SPDX-License-Identifier: AGPL-3.0-or-later

// Medians by sorting networks, which compare the same pairs whatever the values
// are and so do many bins at once. Where there are fewer values than the network
// takes, as many of the lowest and of the highest number fill it up as leave the
// median in the middle.

#include "dispatch.hpp"

#include <evenflow/kernels/median.hpp>

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace evenflow::kernels {

namespace {

constexpr float lowest = std::numeric_limits<float>::lowest();
constexpr float highest = std::numeric_limits<float>::max();

EVENFLOW_KERNEL_INLINE void order(float& a, float& b) noexcept
{
    const float low = b < a ? b : a;
    const float high = b < a ? a : b;
    a = low;
    b = high;
}

EVENFLOW_KERNEL_INLINE void median_of_9(const float* const* rows, std::size_t bins,
                                        float* EVENFLOW_KERNEL_RESTRICT medians) noexcept
{
    const float* const r0 = rows[0];
    const float* const r1 = rows[1];
    const float* const r2 = rows[2];
    const float* const r3 = rows[3];
    const float* const r4 = rows[4];
    const float* const r5 = rows[5];
    const float* const r6 = rows[6];
    const float* const r7 = rows[7];
    const float* const r8 = rows[8];
    for (std::size_t i = 0; i < bins; ++i) {
        float v0 = r0[i];
        float v1 = r1[i];
        float v2 = r2[i];
        float v3 = r3[i];
        float v4 = r4[i];
        float v5 = r5[i];
        float v6 = r6[i];
        float v7 = r7[i];
        float v8 = r8[i];
        order(v1, v2);
        order(v4, v5);
        order(v7, v8);
        order(v0, v1);
        order(v3, v4);
        order(v6, v7);
        order(v1, v2);
        order(v4, v5);
        order(v7, v8);
        order(v0, v3);
        order(v5, v8);
        order(v4, v7);
        order(v3, v6);
        order(v1, v4);
        order(v2, v5);
        order(v4, v7);
        order(v4, v2);
        order(v6, v4);
        order(v4, v2);
        medians[i] = v4;
    }
}

// The fifth lowest of the 10 values from values[i] on.
EVENFLOW_KERNEL_INLINE void median_of_10(const float* EVENFLOW_KERNEL_RESTRICT values,
                                         std::size_t bins,
                                         float* EVENFLOW_KERNEL_RESTRICT medians) noexcept
{
    for (std::size_t i = 0; i < bins; ++i) {
        float v0 = values[i];
        float v1 = values[i + 1];
        float v2 = values[i + 2];
        float v3 = values[i + 3];
        float v4 = values[i + 4];
        float v5 = values[i + 5];
        float v6 = values[i + 6];
        float v7 = values[i + 7];
        float v8 = values[i + 8];
        float v9 = values[i + 9];
        order(v4, v9);
        order(v3, v8);
        order(v2, v7);
        order(v1, v6);
        order(v0, v5);
        order(v1, v4);
        order(v6, v9);
        order(v0, v3);
        order(v5, v8);
        order(v0, v2);
        order(v3, v6);
        order(v7, v9);
        order(v0, v1);
        order(v2, v4);
        order(v5, v7);
        order(v8, v9);
        order(v1, v2);
        order(v4, v6);
        order(v7, v8);
        order(v3, v5);
        order(v2, v5);
        order(v6, v8);
        order(v1, v3);
        order(v4, v7);
        order(v2, v3);
        order(v6, v7);
        order(v3, v4);
        order(v5, v6);
        order(v4, v5);
        medians[i] = v4;
    }
}

EVENFLOW_KERNEL_DISPATCH(dispatch_median_of_9, median_of_9)
EVENFLOW_KERNEL_DISPATCH(dispatch_median_of_10, median_of_10)

} // namespace

MedianOverTime::MedianOverTime(std::size_t bins, std::size_t length)
    : bins_(bins), length_(length), history_(bins * length), lowest_(bins, lowest),
      highest_(bins, highest)
{
    if (length == 0 || length > max_length) {
        throw std::invalid_argument("MedianOverTime: the length must be from 1 to 9");
    }
}

void MedianOverTime::reset() noexcept
{
    filled_ = 0;
    next_ = 0;
}

void MedianOverTime::push(const float* values, float* medians) noexcept
{
    std::copy_n(values, bins_, history_.data() + next_ * bins_);
    next_ = next_ + 1 == length_ ? 0 : next_ + 1;
    filled_ = std::min(filled_ + 1, length_);
    std::array<const float*, max_length> rows{};
    const std::size_t below = (max_length - 1) / 2 - (filled_ - 1) / 2;
    for (std::size_t row = 0; row < max_length; ++row) {
        if (row < filled_) {
            rows[row] = history_.data() + row * bins_;
        } else {
            rows[row] = row < filled_ + below ? lowest_.data() : highest_.data();
        }
    }
    dispatch_median_of_9(static_cast<const float* const*>(rows.data()), bins_, medians);
}

MedianOverFrequency::MedianOverFrequency(std::size_t bins)
    : bins_(bins), padded_(before + bins + after)
{
    if (bins < length) {
        throw std::invalid_argument("MedianOverFrequency: there must be at least 10 bins");
    }
    // At either end the values that are missing are a highest and a lowest in
    // turn, the highest next to the first or the last value. That holds because
    // no window is cut short at both ends.
    for (std::size_t i = 0; i < before; ++i) {
        padded_[before - 1 - i] = i % 2 == 0 ? highest : lowest;
    }
    for (std::size_t i = 0; i < after; ++i) {
        padded_[before + bins + i] = i % 2 == 0 ? highest : lowest;
    }
}

void MedianOverFrequency::filter(const float* values, float* medians) noexcept
{
    std::copy_n(values, bins_, padded_.data() + before);
    dispatch_median_of_10(static_cast<const float*>(padded_.data()), bins_, medians);
}

} // namespace evenflow::kernels
