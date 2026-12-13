// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/kernels/phase.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <random>
#include <vector>

namespace kernels = evenflow::kernels;

namespace {

constexpr std::size_t count = 20'011;

std::vector<float> random_values(double range, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> values(-range, range);
    std::vector<float> out(count);
    std::ranges::generate(out, [&] { return static_cast<float>(values(random)); });
    return out;
}

// How far apart two phases are, round the circle.
double apart(double a, double b)
{
    return std::abs(std::remainder(a - b, 2.0 * std::numbers::pi));
}

} // namespace

TEST_CASE("Polar form has the magnitude and phase of each bin", "[engine][kernels][PERF-1]")
{
    std::vector<float> real = random_values(10.0, 1);
    std::vector<float> imag = random_values(10.0, 2);
    // Along the axes, and nothing at all.
    const std::vector<float> edge_real = {0.0F, 1.0F, -1.0F, 0.0F, 0.0F, 1.0F, -1.0F, 1e-12F};
    const std::vector<float> edge_imag = {0.0F, 0.0F, 0.0F, 1.0F, -1.0F, 1.0F, -1.0F, 1.0F};
    std::ranges::copy(edge_real, real.begin());
    std::ranges::copy(edge_imag, imag.begin());

    std::vector<float> magnitudes(count);
    std::vector<float> phases(count);
    kernels::to_polar(real.data(), imag.data(), magnitudes.data(), phases.data(), count);
    double worst_magnitude = 0.0;
    double worst_phase = 0.0;
    for (std::size_t n = 0; n < count; ++n) {
        const auto re = static_cast<double>(real[n]);
        const auto im = static_cast<double>(imag[n]);
        worst_magnitude = std::max(
            worst_magnitude, std::abs(static_cast<double>(magnitudes[n]) - std::hypot(re, im)));
        worst_phase =
            std::max(worst_phase, apart(static_cast<double>(phases[n]), std::atan2(im, re)));
    }
    CHECK(worst_magnitude < 2e-6);
    CHECK(worst_phase < 4e-7);
    CHECK(phases[0] == 0.0F);
}

TEST_CASE("Polar form turns back into the same bins", "[engine][kernels][PERF-1]")
{
    const std::vector<float> magnitudes = random_values(1.0, 3);
    const std::vector<float> phases = random_values(200.0, 4);
    std::vector<float> real(count);
    std::vector<float> imag(count);
    kernels::from_polar(magnitudes.data(), phases.data(), real.data(), imag.data(), count);
    double worst = 0.0;
    for (std::size_t n = 0; n < count; ++n) {
        const auto magnitude = static_cast<double>(magnitudes[n]);
        const auto phase = static_cast<double>(phases[n]);
        worst = std::max(
            {worst, std::abs(static_cast<double>(real[n]) - magnitude * std::cos(phase)),
             std::abs(static_cast<double>(imag[n]) - magnitude * std::sin(phase))});
    }
    CHECK(worst < 1e-6);
}

TEST_CASE("Wrapped phases point the same way from -pi to pi", "[engine][kernels][PERF-1]")
{
    const std::vector<float> phases = random_values(3000.0, 5);
    std::vector<float> wrapped = phases;
    kernels::wrap_phases(wrapped.data(), wrapped.data(), count); // in place
    double worst = 0.0;
    double furthest = 0.0;
    for (std::size_t n = 0; n < count; ++n) {
        worst = std::max(worst,
                         apart(static_cast<double>(phases[n]), static_cast<double>(wrapped[n])));
        furthest = std::max(furthest, std::abs(static_cast<double>(wrapped[n])));
    }
    CHECK(worst < 2e-6);
    CHECK(furthest < std::numbers::pi + 1e-4);
}

TEST_CASE("A bin's phase advances by its measured turn times the ratio",
          "[engine][kernels][PERF-1]")
{
    // Each bin turns by a little more or less than its number says, and comes in
    // wrapped.
    constexpr std::size_t first = 3;
    constexpr double turn = 2.0 * std::numbers::pi * 256.0 / 4096.0;
    constexpr double ratio = 1.37;
    constexpr std::size_t bins = 2049;
    const std::vector<float> previous = random_values(std::numbers::pi, 6);
    const std::vector<float> previous_out = random_values(std::numbers::pi, 7);
    const std::vector<float> off = random_values(3.0, 8);
    std::vector<float> phases(bins);
    std::vector<double> expected(bins);
    for (std::size_t n = 0; n < bins; ++n) {
        const double turned =
            turn * static_cast<double>(first + n) + static_cast<double>(off[n]);
        phases[n] = static_cast<float>(std::remainder(static_cast<double>(previous[n]) + turned,
                                                      2.0 * std::numbers::pi));
        expected[n] = static_cast<double>(previous_out[n]) + ratio * turned;
    }
    std::vector<float> advanced(bins);
    kernels::advance_phases({.phases = phases.data(),
                             .previous = previous.data(),
                             .previous_out = previous_out.data(),
                             .turn = static_cast<float>(turn),
                             .ratio = static_cast<float>(ratio),
                             .first = first},
                            advanced.data(), bins);
    double worst = 0.0;
    for (std::size_t n = 0; n < bins; ++n) {
        worst = std::max(worst, std::abs(static_cast<double>(advanced[n]) - expected[n]));
    }
    CHECK(worst < 1e-3); // of up to 1100 radians
}
