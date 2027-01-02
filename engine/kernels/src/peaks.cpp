// SPDX-License-Identifier: AGPL-3.0-or-later

#include "dispatch.hpp"

#include <evenflow/kernels/peaks.hpp>

#include <algorithm>
#include <cassert>

namespace evenflow::kernels {

namespace {

// Clears the flag of each value that is not above the one `distance` before it,
// or is below the one `distance` after it.
EVENFLOW_KERNEL_INLINE void drop_lower(const float* EVENFLOW_KERNEL_RESTRICT values,
                                       std::size_t count, std::size_t distance,
                                       std::uint8_t* EVENFLOW_KERNEL_RESTRICT is_peak) noexcept
{
    for (std::size_t i = distance; i < count; ++i) {
        is_peak[i] = values[i] > values[i - distance] ? is_peak[i] : std::uint8_t{0};
    }
    for (std::size_t i = 0; i + distance < count; ++i) {
        is_peak[i] = values[i + distance] > values[i] ? std::uint8_t{0} : is_peak[i];
    }
}

EVENFLOW_KERNEL_DISPATCH(dispatch_drop_lower, drop_lower)

} // namespace

PeakFinder::PeakFinder(std::size_t max_count) : is_peak_(max_count), peaks_(max_count) {}

void PeakFinder::nearest(const float* values, std::size_t count, std::size_t reach,
                         std::int32_t first, std::int32_t* peaks) noexcept
{
    assert(count <= is_peak_.size());
    std::fill_n(is_peak_.begin(), count, std::uint8_t{1});
    for (std::size_t distance = 1; distance <= reach; ++distance) {
        dispatch_drop_lower(values, count, distance, is_peak_.data());
    }
    const auto end = static_cast<std::int32_t>(count);
    std::size_t found = 0;
    for (std::size_t i = 0; i < count; ++i) {
        peaks_[found] = static_cast<std::int32_t>(i);
        found += is_peak_[i];
    }
    if (found == 0) {
        for (std::int32_t i = 0; i < end; ++i) {
            peaks[i] = first + i;
        }
        return;
    }
    std::int32_t i = 0;
    for (std::size_t p = 0; p < found; ++p) {
        // Up to halfway to the next peak, which gets the one in the middle.
        const std::int32_t until = p + 1 < found ? (peaks_[p] + peaks_[p + 1] + 1) / 2 : end;
        const std::int32_t peak = first + peaks_[p];
        // Most peaks get fewer than that: so many at once, which the next peak then overwrites.
        constexpr std::int32_t together = 8;
        do {
            if (i + together > end) {
                std::fill(peaks + i, peaks + until, peak);
                break;
            }
            std::fill_n(peaks + i, together, peak);
            i += together;
        } while (i < until);
        i = until;
    }
}

} // namespace evenflow::kernels
