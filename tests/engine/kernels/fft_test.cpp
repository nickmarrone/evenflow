// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/kernels/fft.hpp>

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <random>
#include <stdexcept>
#include <vector>

using evenflow::kernels::RealFft;

namespace {

template <typename Real>
std::vector<Real> noise(std::size_t count, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> values(-1.0, 1.0);
    std::vector<Real> out(count);
    std::ranges::generate(out, [&] { return static_cast<Real>(values(random)); });
    return out;
}

// Bin `bin` of the transform of `in`, by its definition.
template <typename Real>
std::complex<double> bin_of(const std::vector<Real>& in, std::size_t bin)
{
    std::complex<double> sum;
    for (std::size_t n = 0; n < in.size(); ++n) {
        const double turns =
            static_cast<double>(bin * n % in.size()) / static_cast<double>(in.size());
        sum += static_cast<double>(in[n]) * std::polar(1.0, -2.0 * std::numbers::pi * turns);
    }
    return sum;
}

} // namespace

TEMPLATE_TEST_CASE("A transform gives the bins that its definition does",
                   "[engine][kernels][PERF-1]", float, double)
{
    const double allowed = sizeof(TestType) == sizeof(float) ? 1e-4 : 1e-11;
    for (const std::size_t size : {4U, 8U, 16U, 32U, 64U, 512U, 1024U, 2048U}) {
        const std::vector<TestType> in = noise<TestType>(size, static_cast<unsigned>(size));
        RealFft<TestType> fft(size);
        std::vector<TestType> real(fft.bins());
        std::vector<TestType> imag(fft.bins());
        fft.forward(in.data(), real.data(), imag.data());
        double worst = 0.0;
        for (std::size_t bin = 0; bin < fft.bins(); ++bin) {
            const std::complex<double> got(static_cast<double>(real[bin]),
                                           static_cast<double>(imag[bin]));
            worst = std::max(worst, std::abs(got - bin_of(in, bin)));
        }
        INFO("size " << size);
        CHECK(worst < allowed);
    }
}

TEMPLATE_TEST_CASE("The inverse transform gives back the numbers times the size",
                   "[engine][kernels][PERF-1]", float, double)
{
    const double allowed = sizeof(TestType) == sizeof(float) ? 2e-6 : 1e-14;
    for (const std::size_t size : {4U, 8U, 16U, 32U, 4096U, 8192U}) {
        const std::vector<TestType> in = noise<TestType>(size, static_cast<unsigned>(size));
        RealFft<TestType> fft(size);
        std::vector<TestType> real(fft.bins());
        std::vector<TestType> imag(fft.bins());
        std::vector<TestType> out(size);
        fft.forward(in.data(), real.data(), imag.data());
        fft.inverse(real.data(), imag.data(), out.data());
        double worst = 0.0;
        for (std::size_t n = 0; n < size; ++n) {
            worst = std::max(worst, std::abs(static_cast<double>(out[n]) / static_cast<double>(size)
                                             - static_cast<double>(in[n])));
        }
        INFO("size " << size);
        CHECK(worst < allowed);
    }
}

TEST_CASE("A transform takes only a power of two", "[engine][kernels]")
{
    CHECK_THROWS_AS(RealFft<float>(0), std::invalid_argument);
    CHECK_THROWS_AS(RealFft<float>(2), std::invalid_argument);
    CHECK_THROWS_AS(RealFft<float>(1000), std::invalid_argument);
}
