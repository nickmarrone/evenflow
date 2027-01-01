// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A second-order filter in the transposed direct form II, with the shapes of Bristow-Johnson's
// "Cookbook formulae for audio equalizer biquad filter coefficients", for one side.

#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

struct BiquadShape {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;

    enum class Kind { low_cut, high_cut, bell, low_shelf, high_shelf };

    [[nodiscard]] static BiquadShape of(Kind kind, double hz, double q, double db,
                                        double rate) noexcept EVENFLOW_REALTIME
    {
        const double w = 2.0 * std::numbers::pi * std::min(hz, 0.45 * rate) / rate;
        const double c = std::cos(w);
        const double alpha = std::sin(w) / (2.0 * q);
        const double a = std::pow(10.0, db / 40.0);
        const double root = 2.0 * std::sqrt(a) * alpha;
        switch (kind) {
        case Kind::low_cut:
            return over(1.0 + alpha, 0.5 * (1.0 + c), -(1.0 + c), 0.5 * (1.0 + c), -2.0 * c,
                        1.0 - alpha);
        case Kind::high_cut:
            return over(1.0 + alpha, 0.5 * (1.0 - c), 1.0 - c, 0.5 * (1.0 - c), -2.0 * c,
                        1.0 - alpha);
        case Kind::bell:
            return over(1.0 + alpha / a, 1.0 + alpha * a, -2.0 * c, 1.0 - alpha * a, -2.0 * c,
                        1.0 - alpha / a);
        case Kind::low_shelf:
            return over((a + 1.0) + (a - 1.0) * c + root, a * ((a + 1.0) - (a - 1.0) * c + root),
                        2.0 * a * ((a - 1.0) - (a + 1.0) * c),
                        a * ((a + 1.0) - (a - 1.0) * c - root),
                        -2.0 * ((a - 1.0) + (a + 1.0) * c), (a + 1.0) + (a - 1.0) * c - root);
        case Kind::high_shelf:
            return over((a + 1.0) - (a - 1.0) * c + root, a * ((a + 1.0) + (a - 1.0) * c + root),
                        -2.0 * a * ((a - 1.0) + (a + 1.0) * c),
                        a * ((a + 1.0) + (a - 1.0) * c - root),
                        2.0 * ((a - 1.0) - (a + 1.0) * c), (a + 1.0) - (a - 1.0) * c - root);
        }
        return {};
    }

private:
    [[nodiscard]] static BiquadShape over(double a0, double b0, double b1, double b2, double a1,
                                          double a2) noexcept EVENFLOW_REALTIME
    {
        return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
    }
};

// Of one side, or of both at once (Both).
template <typename Sample>
struct BiquadOf {
    Sample first{};
    Sample second{};

    [[nodiscard]] Sample next(Sample in, const BiquadShape& shape) noexcept EVENFLOW_REALTIME
    {
        const Sample out = shape.b0 * in + first;
        first = shape.b1 * in - shape.a1 * out + second;
        second = shape.b2 * in - shape.a2 * out;
        return out;
    }
};
using Biquad = BiquadOf<double>;

} // namespace evenflow::engine
