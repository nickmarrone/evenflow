// SPDX-License-Identifier: AGPL-3.0-or-later

#include "shaper.hpp"

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <array>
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

namespace {

double worked_out(std::size_t curve, double x) noexcept EVENFLOW_REALTIME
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

// The integral of a curve that takes logarithms, at places so close together that a cubic
// between two of them, which has the curve itself as its slope, is right to 1e-10.
class IntegralTable {
public:
    explicit IntegralTable(std::size_t curve) : curve_(curve)
    {
        for (std::size_t n = 0; n < points_.size(); ++n) {
            const double x = static_cast<double>(n) / per_one - reach;
            points_[n] = {.integral = worked_out(curve, x), .slope = shape_of(curve, x) / per_one};
        }
    }
    [[nodiscard]] double at(double x) const noexcept EVENFLOW_REALTIME
    {
        if (!(std::abs(x) < reach)) {
            return worked_out(curve_, x);
        }
        const double place = (x + reach) * per_one;
        const auto n = static_cast<std::size_t>(place);
        const double t = place - static_cast<double>(n);
        const Point& a = points_[n];
        const Point& b = points_[n + 1];
        const double rise = b.integral - a.integral;
        return a.integral
               + t * (a.slope + t * (3.0 * rise - 2.0 * a.slope - b.slope
                                     + t * (a.slope + b.slope - 2.0 * rise)));
    }

private:
    static constexpr double reach = 8.0;
    static constexpr double per_one = 128.0;
    struct Point {
        double integral = 0.0;
        double slope = 0.0; // from here to the next, as if it went on so
    };
    std::size_t curve_;
    // One more than there are, as the last place may be rounded up to the end.
    std::array<Point, static_cast<std::size_t>(2.0 * reach * per_one) + 2> points_{};
};

// Made before anything plays.
const IntegralTable soft_table{ShapeCurve::soft};
const IntegralTable tape_table{ShapeCurve::tape};
const IntegralTable tube_table{ShapeCurve::tube};

} // namespace

double shape_integral(std::size_t curve, double x) noexcept EVENFLOW_REALTIME
{
    switch (curve) {
    case ShapeCurve::tape: return tape_table.at(x);
    case ShapeCurve::tube: return tube_table.at(x);
    case ShapeCurve::hard:
    case ShapeCurve::fold:
    case ShapeCurve::sine: return worked_out(curve, x);
    default: return soft_table.at(x);
    }
}

namespace {

Both both_integrals(std::size_t curve, Both x) noexcept EVENFLOW_REALTIME
{
    return x.each([curve](double side) noexcept EVENFLOW_REALTIME {
        return shape_integral(curve, side);
    });
}

} // namespace

void Shaper::aim(std::size_t curve, std::size_t fade) noexcept EVENFLOW_REALTIME
{
    if (!started_) {
        started_ = true;
        now_ = {.curve = curve, .integral = both_integrals(curve, last_)};
        return;
    }
    if (curve == now_.curve || left_ != 0) {
        return; // one at a time
    }
    former_ = now_;
    now_ = {.curve = curve, .integral = both_integrals(curve, last_)};
    left_ = fade_ = std::max<std::size_t>(fade, 1);
}

Both Shaper::mean(One& one, Both in) const noexcept EVENFLOW_REALTIME
{
    const Both integral = both_integrals(one.curve, in);
    const Both way = in - last_;
    // Over a short way the difference is all rounding, and the curve is straight.
    const std::array<bool, 2> far{std::abs(way[0]) > 1.0e-4, std::abs(way[1]) > 1.0e-4};
    Both out;
    if (far[0] && far[1]) {
        out = (integral - one.integral) / way;
    } else {
        const auto of = [&](std::size_t side) noexcept EVENFLOW_REALTIME {
            return far[side] ? (integral[side] - one.integral[side]) / way[side]
                             : shape_of(one.curve, 0.5 * (in[side] + last_[side]));
        };
        out = {of(0), of(1)};
    }
    one.integral = integral;
    return out;
}

Both Shaper::next(Both in) noexcept EVENFLOW_REALTIME
{
    Both out = mean(now_, in);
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
    now_.integral = both_integrals(now_.curve, level);
}

} // namespace evenflow::engine
