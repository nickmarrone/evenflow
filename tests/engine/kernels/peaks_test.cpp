// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/kernels/peaks.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

using evenflow::kernels::PeakFinder;

namespace {

std::vector<std::int32_t> peaks_of(const std::vector<float>& values, std::size_t reach,
                                   std::int32_t first = 0)
{
    std::vector<std::int32_t> peaks(values.size());
    PeakFinder(values.size()).nearest(values.data(), values.size(), reach, first, peaks.data());
    return peaks;
}

} // namespace

TEST_CASE("Each bin gets the peak nearest to it", "[engine][kernels][PERF-1]")
{
    // The bin halfway between two peaks gets the later one.
    CHECK(peaks_of({1, 5, 1, 0, 1, 7, 2}, 1) == std::vector<std::int32_t>{1, 1, 1, 5, 5, 5, 5});
    // From two bins away the 5 is hidden by the 7.
    CHECK(peaks_of({1, 5, 1, 7, 2}, 2) == std::vector<std::int32_t>{3, 3, 3, 3, 3});
    // The first of equal values is the peak.
    CHECK(peaks_of({1, 4, 4, 4, 1}, 1) == std::vector<std::int32_t>{1, 1, 1, 1, 1});
    // Numbered from `first`.
    CHECK(peaks_of({0, 3, 0}, 1, 100) == std::vector<std::int32_t>{101, 101, 101});
    CHECK(peaks_of({}, 1).empty());
}

TEST_CASE("Peaks are those of the definition in any spectrum", "[engine][kernels][PERF-1]")
{
    std::mt19937 random(1);
    std::uniform_int_distribution<int> values(0, 9);
    for (std::size_t count = 1; count < 80; ++count) {
        for (std::size_t reach = 1; reach <= 4; ++reach) {
            std::vector<float> spectrum(count);
            std::ranges::generate(spectrum, [&] { return static_cast<float>(values(random)); });
            std::vector<std::size_t> peaks;
            for (std::size_t i = 0; i < count; ++i) {
                bool peak = true;
                for (std::size_t d = 1; d <= reach; ++d) {
                    peak = peak && (d > i || spectrum[i] > spectrum[i - d])
                           && (i + d >= count || spectrum[i] >= spectrum[i + d]);
                }
                if (peak) {
                    peaks.push_back(i);
                }
            }
            std::vector<std::int32_t> expected(count);
            for (std::size_t i = 0; i < count; ++i) {
                std::size_t nearest = i;
                std::size_t distance = count;
                for (const std::size_t peak : peaks) {
                    const std::size_t d = peak > i ? peak - i : i - peak;
                    if (d <= distance) {
                        distance = d;
                        nearest = peak;
                    }
                }
                expected[i] = static_cast<std::int32_t>(nearest);
            }
            INFO("count " << count << ", reach " << reach);
            REQUIRE(peaks_of(spectrum, reach) == expected);
        }
    }
}
