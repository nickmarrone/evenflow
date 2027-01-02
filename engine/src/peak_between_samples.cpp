// SPDX-License-Identifier: AGPL-3.0-or-later

#include "peak_between_samples.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace evenflow::engine {

namespace {

// The modified Bessel function of the first kind, for Kaiser's window.
double bessel(double x) noexcept
{
    double sum = 1.0;
    double term = 1.0;
    for (int n = 1; n < 30; ++n) {
        term *= (x / (2.0 * n)) * (x / (2.0 * n));
        sum += term;
    }
    return sum;
}

double top_of(double before, double middle, double after) noexcept EVENFLOW_REALTIME
{
    const double height = std::abs(middle);
    const double bend = before - 2.0 * middle + after;
    if (height < std::abs(before) || height < std::abs(after) || bend == 0.0) {
        return height;
    }
    const double slope = after - before;
    return std::abs(middle - slope * slope / (8.0 * bend));
}

} // namespace

PeakBetweenSamples::PeakBetweenSamples() noexcept
{
    constexpr double beta = 4.8;
    constexpr double half = static_cast<double>(taps) / 2.0;
    for (std::size_t point = 0; point < points; ++point) {
        const double at = half - 1.0 + static_cast<double>(point + 1) / (points + 1.0);
        double sum = 0.0;
        for (std::size_t n = 0; n < taps; ++n) {
            const double x = static_cast<double>(n) - at;
            const double place = x / half;
            const double window =
                bessel(beta * std::sqrt(std::max(0.0, 1.0 - place * place))) / bessel(beta);
            const double angle = std::numbers::pi * x;
            weights_[n][point] = std::sin(angle) / angle * window;
            sum += weights_[n][point];
        }
        for (auto& weights : weights_) {
            weights[point] /= sum;
        }
    }
}

double PeakBetweenSamples::next(double in) noexcept EVENFLOW_REALTIME
{
    last_[write_] = in;
    last_[write_ + taps] = in;
    write_ = write_ + 1 == taps ? 0 : write_ + 1;
    const double* const row = last_.data() + write_; // the oldest first

    double largest = 0.0;
    const auto add = [&](double point) noexcept EVENFLOW_REALTIME {
        largest = std::max(largest, top_of(before_, middle_, point));
        before_ = middle_;
        middle_ = point;
    };
    add(row[taps / 2 - 1]);
    // All of the points at once: a compiler may not do the additions of one sum in another
    // order, but it may do several sums side by side.
    std::array<double, lanes> sums{};
    for (std::size_t n = 0; n < taps; ++n) {
        for (std::size_t lane = 0; lane < lanes; ++lane) {
            sums[lane] += weights_[n][lane] * row[n];
        }
    }
    for (std::size_t point = 0; point < points; ++point) {
        add(sums[point]);
    }
    return std::max(std::exchange(former_, largest), largest);
}

void PeakBetweenSamples::reset() noexcept EVENFLOW_REALTIME
{
    last_.fill(0.0);
    write_ = 0;
    before_ = middle_ = former_ = 0.0;
}

} // namespace evenflow::engine
