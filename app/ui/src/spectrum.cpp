// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/spectrum.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace evenflow::app {

namespace {

// An in-place radix-2 transform; `values.size()` is a power of two.
void transform(std::vector<std::complex<double>>& values)
{
    const std::size_t size = values.size();
    for (std::size_t n = 1, reversed = 0; n < size; ++n) {
        std::size_t bit = size >> 1U;
        for (; (reversed & bit) != 0; bit >>= 1U) {
            reversed ^= bit;
        }
        reversed ^= bit;
        if (n < reversed) {
            std::swap(values[n], values[reversed]);
        }
    }
    for (std::size_t length = 2; length <= size; length <<= 1U) {
        const double angle = -2.0 * std::numbers::pi / static_cast<double>(length);
        const std::complex<double> step{std::cos(angle), std::sin(angle)};
        for (std::size_t start = 0; start < size; start += length) {
            std::complex<double> turn{1.0, 0.0};
            for (std::size_t n = 0; n < length / 2; ++n) {
                const std::complex<double> even = values[start + n];
                const std::complex<double> odd = values[start + n + length / 2] * turn;
                values[start + n] = even + odd;
                values[start + n + length / 2] = even - odd;
                turn *= step;
            }
        }
    }
}

} // namespace

std::vector<double> picture_frequencies(std::size_t count)
{
    std::vector<double> frequencies(count);
    for (std::size_t n = 0; n < count; ++n) {
        const double part =
            count > 1 ? static_cast<double>(n) / static_cast<double>(count - 1) : 0.0;
        frequencies[n] = 20.0 * std::pow(1000.0, part);
    }
    return frequencies;
}

std::vector<double> spectrum_db(std::span<const float> samples, double sample_rate,
                                std::span<const double> frequencies)
{
    const std::size_t size = samples.size();
    if (size < 2 || (size & (size - 1)) != 0) {
        throw std::invalid_argument("A spectrum needs a power of two of samples.");
    }
    // A Hann window, and amplitudes scaled by its sum so a sine reads its peak.
    std::vector<std::complex<double>> values(size);
    double window_sum = 0.0;
    for (std::size_t n = 0; n < size; ++n) {
        const double window =
            0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(n)
                                 / static_cast<double>(size));
        window_sum += window;
        values[n] = static_cast<double>(samples[n]) * window;
    }
    transform(values);
    const std::size_t bins = size / 2 + 1;
    std::vector<double> amplitude(bins);
    for (std::size_t k = 0; k < bins; ++k) {
        amplitude[k] = 2.0 * std::abs(values[k]) / window_sum;
    }

    const double bin_hz = sample_rate / static_cast<double>(size);
    const auto at = [&](double hz) {
        const double place = std::clamp(hz / bin_hz, 0.0, static_cast<double>(bins - 1));
        const auto below = static_cast<std::size_t>(place);
        const std::size_t above = std::min(below + 1, bins - 1);
        const double part = place - static_cast<double>(below);
        return amplitude[below] + (amplitude[above] - amplitude[below]) * part;
    };
    const double floor = std::pow(10.0, spectrum_floor_db / 20.0);
    std::vector<double> levels(frequencies.size());
    for (std::size_t n = 0; n < frequencies.size(); ++n) {
        const double hz = frequencies[n];
        // The neighbours; past either end, one as far as the other.
        const std::size_t last = frequencies.size() - 1;
        const double before = n > 0 ? frequencies[n - 1] : hz * hz / frequencies[std::min(n + 1, last)];
        const double after = n < last ? frequencies[n + 1] : hz * hz / before;
        const double low = std::sqrt(before * hz);
        const double high = std::sqrt(hz * after);
        double loudest = at(hz);
        for (auto k = static_cast<std::size_t>(std::ceil(low / bin_hz));
             k < bins && static_cast<double>(k) * bin_hz <= high; ++k) {
            loudest = std::max(loudest, amplitude[k]);
        }
        levels[n] = 20.0 * std::log10(std::max(loudest, floor));
    }
    return levels;
}

} // namespace evenflow::app
