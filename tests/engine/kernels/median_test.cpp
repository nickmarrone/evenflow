// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/kernels/median.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <random>
#include <stdexcept>
#include <vector>

using evenflow::kernels::MedianOverFrequency;
using evenflow::kernels::MedianOverTime;

namespace {

float lower_median(std::vector<float> values)
{
    std::ranges::sort(values);
    return values[(values.size() - 1) / 2];
}

// Few different values, so that many are equal.
std::vector<float> random_values(std::size_t count, std::mt19937& random)
{
    std::uniform_int_distribution<int> values(0, 12);
    std::vector<float> out(count);
    std::ranges::generate(out, [&] { return static_cast<float>(values(random)); });
    return out;
}

} // namespace

TEST_CASE("The median over time is that of the last values of each bin",
          "[engine][kernels][PERF-1]")
{
    constexpr std::size_t bins = 37;
    std::mt19937 random(1);
    for (std::size_t length = 1; length <= MedianOverTime::max_length; ++length) {
        MedianOverTime median(bins, length);
        for (int pass = 0; pass < 2; ++pass) {
            std::vector<std::vector<float>> rows;
            for (std::size_t row = 0; row < 25; ++row) {
                rows.push_back(random_values(bins, random));
                std::vector<float> medians(bins);
                median.push(rows.back().data(), medians.data());
                std::vector<float> expected(bins);
                const std::size_t from = rows.size() > length ? rows.size() - length : 0;
                for (std::size_t bin = 0; bin < bins; ++bin) {
                    std::vector<float> last;
                    for (std::size_t r = from; r < rows.size(); ++r) {
                        last.push_back(rows[r][bin]);
                    }
                    expected[bin] = lower_median(last);
                }
                INFO("length " << length << ", pass " << pass << ", row " << row);
                REQUIRE(medians == expected);
            }
            median.reset(); // as new
        }
    }
    CHECK_THROWS_AS(MedianOverTime(bins, 0), std::invalid_argument);
    CHECK_THROWS_AS(MedianOverTime(bins, MedianOverTime::max_length + 1), std::invalid_argument);
}

TEST_CASE("The median over frequency is that of the bins around each one",
          "[engine][kernels][PERF-1]")
{
    std::mt19937 random(2);
    for (std::size_t bins = MedianOverFrequency::length; bins < 60; ++bins) {
        const std::vector<float> values = random_values(bins, random);
        std::vector<float> medians(bins);
        MedianOverFrequency(bins).filter(values.data(), medians.data());
        std::vector<float> expected(bins);
        for (std::size_t bin = 0; bin < bins; ++bin) {
            const std::size_t from = bin > 4 ? bin - 4 : 0;
            const std::size_t to = std::min(bins, bin + 6);
            expected[bin] = lower_median({values.begin() + static_cast<std::ptrdiff_t>(from),
                                          values.begin() + static_cast<std::ptrdiff_t>(to)});
        }
        INFO("bins " << bins);
        REQUIRE(medians == expected);
    }
    CHECK_THROWS_AS(MedianOverFrequency(MedianOverFrequency::length - 1), std::invalid_argument);
}
