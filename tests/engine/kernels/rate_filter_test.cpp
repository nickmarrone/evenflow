// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/kernels/rate_filter.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstddef>
#include <random>
#include <utility>
#include <vector>

using evenflow::kernels::RateFilter;

TEST_CASE("The rate filter weighs the inputs around each output", "[engine][kernels][AUD-5]")
{
    const auto [up, down] = GENERATE(std::pair<std::size_t, std::size_t>{160, 147},
                                     std::pair<std::size_t, std::size_t>{147, 640},
                                     std::pair<std::size_t, std::size_t>{2, 1},
                                     std::pair<std::size_t, std::size_t>{1, 3});
    const std::size_t reach = GENERATE(std::size_t{4}, std::size_t{143});
    CAPTURE(up, down, reach);
    std::mt19937 random(7);
    std::uniform_real_distribution<float> number(-1.0F, 1.0F);
    RateFilter filter(up, down, reach);
    REQUIRE(filter.taps() >= 2 * reach + 1);
    for (std::size_t phase = 0; phase < up; ++phase) {
        for (std::size_t tap = 0; tap < filter.taps(); ++tap) {
            filter.weight(phase, tap) = number(random);
        }
    }
    constexpr std::size_t count = 500;
    std::vector<float> input(reach + count * down / up + filter.taps());
    for (float& sample : input) {
        sample = number(random);
    }
    std::vector<float> output(count);
    filter.run(input.data() + reach, output.data(), count);

    double worst = 0.0;
    for (std::size_t n = 0; n < count; ++n) {
        double sum = 0.0;
        for (std::size_t tap = 0; tap < filter.taps(); ++tap) {
            sum += static_cast<double>(filter.weight(n * down % up, tap))
                   * static_cast<double>(input[n * down / up + tap]);
        }
        worst = std::max(worst, std::abs(sum - static_cast<double>(output[n])));
    }
    CHECK(worst < 1.0e-6);
}
