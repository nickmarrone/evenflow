// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace evenflow::kernels {

// Medians over time and over frequency, as Rubber Band's classifier takes them
// of every bin of a spectrum (see cmake/ThirdParty.cmake). A median of an even
// number of values is the lower of the middle two. Construction and reset()
// aside, real-time safe (RT-1).

// The median of the last values of each of `bins` series, up to 9 of them.
class MedianOverTime {
public:
    static constexpr std::size_t max_length = 9;

    // Throws std::invalid_argument when `length` is 0 or above max_length.
    MedianOverTime(std::size_t bins, std::size_t length);

    // Forgets every value. Real-time safe too.
    void reset() noexcept;

    // Adds one value to each series and gives the median of each. Until
    // `length` values have come, of those that have.
    void push(const float* values, float* medians) noexcept;

private:
    std::size_t bins_;
    std::size_t length_;
    std::size_t filled_ = 0;
    std::size_t next_ = 0;
    std::vector<float> history_; // length_ rows of bins_
    std::vector<float> lowest_;
    std::vector<float> highest_;
};

// The median of the 10 values around each one: from 4 before it to 5 after it,
// or those of them that there are.
class MedianOverFrequency {
public:
    static constexpr std::size_t length = 10;

    // Throws std::invalid_argument when there are fewer than `length` bins.
    explicit MedianOverFrequency(std::size_t bins);

    void filter(const float* values, float* medians) noexcept;

private:
    static constexpr std::size_t before = 4;
    static constexpr std::size_t after = 5;

    std::size_t bins_;
    std::vector<float> padded_;
};

} // namespace evenflow::kernels
