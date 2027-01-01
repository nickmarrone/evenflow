// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The curves of the saturator and the distortion (SAT-1, DST-1), both sides at once. Between two samples
// the mean of the curve is taken, from its antiderivative (Parker, Zavalishin and Le Bivic,
// "Reducing the aliasing of nonlinear waveshaping using continuous-time convolution", DAFx
// 2016), which leaves far less to fold back than the curve itself. That is half a sample late,
// as the mean of two samples is.

#include <evenflow/engine/realtime.hpp>

#include "both_sides.hpp"

#include <cstddef>

namespace evenflow::engine {

// One of ShapeCurve. Each goes through 0 as steeply as the sound itself.
[[nodiscard]] double shape_of(std::size_t curve, double x) noexcept EVENFLOW_REALTIME;
[[nodiscard]] double shape_integral(std::size_t curve, double x) noexcept EVENFLOW_REALTIME;

class Shaper {
public:
    // Goes over to another curve in `fade` samples. The first one it has at once.
    void aim(std::size_t curve, std::size_t fade) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Both next(Both in) noexcept EVENFLOW_REALTIME;
    // A steady level, by the same curves.
    [[nodiscard]] double steady(double level) const noexcept EVENFLOW_REALTIME;
    // It has had this level for ever.
    void rest_at(double level) noexcept EVENFLOW_REALTIME;
    void reset() noexcept EVENFLOW_REALTIME { *this = {}; }

private:
    struct One {
        std::size_t curve = 0;
        Both integral{}; // at the last sample
    };
    [[nodiscard]] Both mean(One& one, Both in) const noexcept EVENFLOW_REALTIME;

    One now_{};
    One former_{};
    Both last_{};
    std::size_t left_ = 0; // of the fade
    std::size_t fade_ = 1;
    bool started_ = false;
};

} // namespace evenflow::engine
