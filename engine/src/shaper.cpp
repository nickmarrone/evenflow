// SPDX-License-Identifier: AGPL-3.0-or-later

#include "shaper.hpp"

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

double log_cosh(double x) noexcept EVENFLOW_REALTIME
{
    const double size = std::abs(x);
    return size + std::log1p(std::exp(-2.0 * size)) - std::numbers::ln2;
}

// Where in one turn of the fold, which is four long: from -1, where it turns up, to 3.
double in_fold(double x) noexcept EVENFLOW_REALTIME
{
    return x - 4.0 * std::floor((x + 1.0) * 0.25);
}

} // namespace

double shape_of(std::size_t curve, double x) noexcept EVENFLOW_REALTIME
{
    constexpr double quarter = std::numbers::pi / 2.0;
    switch (curve) {
    case ShapeCurve::tape: return std::atan(quarter * x) / quarter;
    case ShapeCurve::tube: return x > 0.0 ? -std::expm1(-x) : std::tanh(x);
    case ShapeCurve::hard: return std::clamp(x, -1.0, 1.0);
    case ShapeCurve::fold: {
        const double at = in_fold(x);
        return at <= 1.0 ? at : 2.0 - at;
    }
    case ShapeCurve::sine: return std::sin(x);
    default: return std::tanh(x);
    }
}

double shape_integral(std::size_t curve, double x) noexcept EVENFLOW_REALTIME
{
    constexpr double quarter = std::numbers::pi / 2.0;
    switch (curve) {
    case ShapeCurve::tape:
        return (x * std::atan(quarter * x)
                - std::log1p(quarter * quarter * x * x) / (2.0 * quarter))
               / quarter;
    case ShapeCurve::tube: return x > 0.0 ? x + std::expm1(-x) : log_cosh(x);
    case ShapeCurve::hard: {
        const double size = std::abs(x);
        return size <= 1.0 ? 0.5 * x * x : size - 0.5;
    }
    case ShapeCurve::fold: {
        const double at = in_fold(x);
        return at <= 1.0 ? 0.5 * at * at : 1.0 - 0.5 * (at - 2.0) * (at - 2.0);
    }
    case ShapeCurve::sine: return 1.0 - std::cos(x);
    default: return log_cosh(x);
    }
}

void Shaper::aim(std::size_t curve, std::size_t fade) noexcept EVENFLOW_REALTIME
{
    if (!started_) {
        started_ = true;
        now_ = {.curve = curve, .integral = shape_integral(curve, last_)};
        return;
    }
    if (curve == now_.curve || left_ != 0) {
        return; // one at a time
    }
    former_ = now_;
    now_ = {.curve = curve, .integral = shape_integral(curve, last_)};
    left_ = fade_ = std::max<std::size_t>(fade, 1);
}

double Shaper::mean(One& one, double in) const noexcept EVENFLOW_REALTIME
{
    const double integral = shape_integral(one.curve, in);
    const double way = in - last_;
    // Over a short way the difference is all rounding, and the curve is straight.
    const double out = std::abs(way) > 1.0e-4 ? (integral - one.integral) / way
                                              : shape_of(one.curve, 0.5 * (in + last_));
    one.integral = integral;
    return out;
}

double Shaper::next(double in) noexcept EVENFLOW_REALTIME
{
    double out = mean(now_, in);
    if (left_ != 0) {
        --left_;
        const double share = static_cast<double>(left_) / static_cast<double>(fade_);
        out += share * (mean(former_, in) - out);
    }
    last_ = in;
    return out;
}

double Shaper::steady(double level) const noexcept EVENFLOW_REALTIME
{
    const double out = shape_of(now_.curve, level);
    if (left_ == 0) {
        return out;
    }
    const double share = static_cast<double>(left_) / static_cast<double>(fade_);
    return out + share * (shape_of(former_.curve, level) - out);
}

void Shaper::rest_at(double level) noexcept EVENFLOW_REALTIME
{
    last_ = level;
    left_ = 0;
    now_.integral = shape_integral(now_.curve, level);
}

} // namespace evenflow::engine
