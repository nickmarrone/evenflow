// SPDX-License-Identifier: AGPL-3.0-or-later

#include "swept_delay.hpp"

#include "small_solve.hpp"

#include <bit>
#include <numbers>

namespace evenflow::engine {

BetweenSamples::BetweenSamples()
{
    constexpr double top = 0.6 * std::numbers::pi; // where the sound counts
    constexpr double above = 4.0e-4;               // how much what is above it does
    constexpr double at_rest = 1.0e4;              // and how much a steady value does
    // The integral of cos(k w) over all of it, weighed so.
    const auto integral = [](double k) {
        const auto up_to = [k](double w) { return k == 0.0 ? w : std::sin(k * w) / k; };
        return up_to(top) + above * (up_to(std::numbers::pi) - up_to(top)) + at_rest;
    };
    for (std::size_t place = 0; place <= places; ++place) {
        const double fraction = static_cast<double>(place) / static_cast<double>(places);
        std::array<std::array<double, points>, points> a{};
        std::array<double, points> b{};
        for (std::size_t row = 0; row < points; ++row) {
            for (std::size_t column = 0; column < points; ++column) {
                a[row][column] = integral(static_cast<double>(row) - static_cast<double>(column));
            }
            b[row] = integral(static_cast<double>(row) - 2.0 - fraction);
        }
        table_[place] = solved(a, b);
    }
}

std::array<double, BetweenSamples::points> BetweenSamples::weights(double fraction) const noexcept
    EVENFLOW_REALTIME
{
    const double at = fraction * static_cast<double>(places);
    const auto place = std::min(static_cast<std::size_t>(at), places - 1);
    const double share = at - static_cast<double>(place);
    std::array<double, points> out{};
    for (std::size_t n = 0; n < points; ++n) {
        out[n] = table_[place][n] + share * (table_[place + 1][n] - table_[place][n]);
    }
    return out;
}

SweptDelay::SweptDelay(double frames)
    : ring_(std::bit_ceil(static_cast<std::size_t>(std::ceil(frames)) + BetweenSamples::points)),
      mask_(ring_.size() - 1), longest_(frames)
{
}

void SweptDelay::put(double sample) noexcept EVENFLOW_REALTIME
{
    last_ = (last_ + 1) & mask_;
    ring_[last_] = sample;
}

double SweptDelay::ago(double frames, const BetweenSamples& between) const noexcept
    EVENFLOW_REALTIME
{
    const double held = std::clamp(frames, BetweenSamples::shortest, longest_);
    const auto whole = static_cast<std::size_t>(held);
    const auto weights = between.weights(held - static_cast<double>(whole));
    double sum = 0.0;
    for (std::size_t n = 0; n < BetweenSamples::points; ++n) { // from two before the place
        sum += weights[n] * ring_[(last_ + ring_.size() - (whole + n - 2)) & mask_];
    }
    return sum;
}

void SweptDelay::reset() noexcept EVENFLOW_REALTIME
{
    std::ranges::fill(ring_, 0.0);
}

} // namespace evenflow::engine
