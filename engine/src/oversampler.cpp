// SPDX-License-Identifier: AGPL-3.0-or-later

#include "oversampler.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace evenflow::engine {

namespace {

// From 20 to 24.1 kHz at 44.1 kHz; the later ones have far more room.
constexpr std::array<std::size_t, 3> halves{32, 6, 5};

double bessel(double x) noexcept // the modified one of the first kind, for Kaiser's window
{
    double sum = 1.0;
    double term = 1.0;
    for (int n = 1; n < 40; ++n) {
        term *= (x / (2.0 * n)) * (x / (2.0 * n));
        sum += term;
    }
    return sum;
}

} // namespace

HalfbandFir::HalfbandFir(std::size_t half) : half_(half), weights_(2 * half)
{
    constexpr double beta = 9.0; // 90 dB
    const auto middle = static_cast<double>(2 * half - 1);
    double sum = 0.0;
    for (std::size_t n = 0; n < weights_.size(); ++n) {
        const double x = static_cast<double>(2 * n) - middle;
        const double place = x / (middle + 1.0);
        const double angle = 0.5 * std::numbers::pi * x;
        weights_[n] = std::sin(angle) / angle * bessel(beta * std::sqrt(1.0 - place * place));
        sum += weights_[n];
    }
    for (double& weight : weights_) {
        weight *= 0.5 / sum;
    }
    for (Row* const row : {&up_, &down_first_, &down_second_}) {
        row->values.assign(4 * half, 0.0);
    }
}

void HalfbandFir::Row::put(double value) noexcept EVENFLOW_REALTIME
{
    const std::size_t length = values.size() / 2;
    values[write] = value;
    values[write + length] = value;
    write = write + 1 == length ? 0 : write + 1;
}

double HalfbandFir::Row::ago(std::size_t count) const noexcept EVENFLOW_REALTIME
{
    return values[write + values.size() / 2 - 1 - count];
}

double HalfbandFir::filtered(const Row& row) const noexcept EVENFLOW_REALTIME
{
    const double* const values = row.values.data() + row.write;
    const double* const weights = weights_.data(); // the same from both ends
    const std::size_t count = weights_.size();
    // Four sums side by side, as a compiler may not change the order of one.
    std::array<double, 4> sums{};
    std::size_t at = 0;
    for (; at + sums.size() <= count; at += sums.size()) {
        for (std::size_t n = 0; n < sums.size(); ++n) {
            sums[n] += weights[at + n] * values[at + n];
        }
    }
    double rest = 0.0;
    for (; at < count; ++at) {
        rest += weights[at] * values[at];
    }
    return (sums[0] + sums[2]) + (sums[1] + sums[3]) + rest;
}

std::array<double, 2> HalfbandFir::up(double in) noexcept EVENFLOW_REALTIME
{
    up_.put(in);
    return {2.0 * filtered(up_), up_.ago(half_ - 1)};
}

double HalfbandFir::down(double first, double second) noexcept EVENFLOW_REALTIME
{
    down_first_.put(first);
    const double out = filtered(down_first_) + 0.5 * down_second_.ago(half_ - 1);
    down_second_.put(second);
    return out;
}

void HalfbandFir::reset() noexcept EVENFLOW_REALTIME
{
    for (Row* const row : {&up_, &down_first_, &down_second_}) {
        std::ranges::fill(row->values, 0.0);
        row->write = 0;
    }
}

Oversampler::Oversampler(std::size_t doublings, bool live) : doublings_(doublings), live_(live)
{
    if (live) {
        return;
    }
    for (std::size_t n = 0; n < doublings; ++n) {
        filters_.emplace_back(halves[n]);
    }
    // From the highest rate down: each has a delay of its own and that of those above it, in
    // its frames. Where that is an odd number of them, one more is kept back.
    for (std::size_t n = doublings; n-- > 0;) {
        latency_ += filters_[n].latency();
        if (n > 0) {
            keeps_[n] = latency_ % 2 != 0;
            latency_ = (latency_ + 1) / 2;
        }
    }
}

void Oversampler::up(double in, std::span<double, most> out) noexcept EVENFLOW_REALTIME
{
    out[0] = in;
    for (std::size_t n = 0; n < doublings_; ++n) {
        // Room is made from the last, in place; the filter has to have them in order.
        for (std::size_t at = std::size_t{1} << n; at-- > 0;) {
            out[2 * at] = out[at];
        }
        for (std::size_t at = 0; at < std::size_t{1} << n; ++at) {
            const std::array<double, 2> two =
                live_ ? live_filters_[n].up(out[2 * at]) : filters_[n].up(out[2 * at]);
            out[2 * at] = two[0];
            out[2 * at + 1] = two[1];
        }
    }
}

double Oversampler::down(std::span<const double, most> in) noexcept EVENFLOW_REALTIME
{
    std::array<double, most> values{};
    std::copy_n(in.begin(), times(), values.begin());
    for (std::size_t n = doublings_; n-- > 0;) {
        for (std::size_t at = 0; at < std::size_t{1} << n; ++at) {
            const double first = values[2 * at];
            const double second = values[2 * at + 1];
            if (live_) {
                values[at] = live_filters_[n].down(first, second);
            } else {
                const double out = filters_[n].down(first, second);
                values[at] = keeps_[n] ? std::exchange(kept_[n], out) : out;
            }
        }
    }
    return values[0];
}

void Oversampler::reset() noexcept EVENFLOW_REALTIME
{
    for (HalfbandFir& filter : filters_) {
        filter.reset();
    }
    for (HalfbandIir& filter : live_filters_) {
        filter.reset();
    }
    kept_.fill(0.0);
}

} // namespace evenflow::engine
