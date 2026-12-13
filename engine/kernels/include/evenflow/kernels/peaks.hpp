// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::kernels {

// Finds the peak nearest to each bin of a spectrum, as Rubber Band needs it to
// lock phases (see cmake/ThirdParty.cmake). Construction allocates; nearest()
// is real-time safe (RT-1).
class PeakFinder {
public:
    explicit PeakFinder(std::size_t max_count);

    // A peak is above the `reach` values before it and not below the `reach`
    // after it, as far as there are any. For each of `count` values, writes
    // `first` plus the index of the nearest peak: the later of two as near, or
    // the value's own index where there is no peak at all.
    void nearest(const float* values, std::size_t count, std::size_t reach, std::int32_t first,
                 std::int32_t* peaks) noexcept;

private:
    std::vector<std::uint8_t> is_peak_;
    std::vector<std::int32_t> peaks_;
};

} // namespace evenflow::kernels
