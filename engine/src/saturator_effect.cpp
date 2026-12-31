// SPDX-License-Identifier: AGPL-3.0-or-later

#include "saturator_effect.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

constexpr double fade_seconds = 0.01;  // FX-2
constexpr double direct_hz = 5.0;      // below it, what comes of the bias is taken off
constexpr double tilt_hz = 700.0;
constexpr double most_tilt_db = 12.0;  // at 100 %, up at one end and down at the other
constexpr double medium_level = 0.25;  // the sine that Same Loudness goes by
constexpr std::size_t makeup_every = 16; // frames

double gain_of(double db) noexcept EVENFLOW_REALTIME
{
    return std::pow(10.0, db / 20.0);
}

} // namespace

SaturatorShape::SaturatorShape(double sample_rate, std::size_t times)
    : rate_(sample_rate * static_cast<double>(times)),
      fade_(static_cast<std::size_t>(std::lround(rate_ * fade_seconds))),
      fade_frames_(static_cast<std::size_t>(std::lround(sample_rate * fade_seconds))),
      direct_step_(1.0 - std::exp(-2.0 * std::numbers::pi * direct_hz / sample_rate))
{
}

double SaturatorShape::Tilt::next(double in, double gain, double step) noexcept EVENFLOW_REALTIME
{
    const double way = (in - low) * step;
    const double under = low + way;
    low = under + way;
    return gain * (in - under) + under / gain;
}

double SaturatorShape::makeup() const noexcept EVENFLOW_REALTIME
{
    // Over one turn of the sine: what is left of the direct voltage does not count.
    constexpr std::size_t points = 32;
    double sum = 0.0;
    double squares = 0.0;
    for (std::size_t n = 0; n < points; ++n) {
        const double angle =
            2.0 * std::numbers::pi * (static_cast<double>(n) + 0.5) / static_cast<double>(points);
        const double out = shape_of(curve_, bias_ + drive_ * medium_level * std::sin(angle));
        sum += out;
        squares += out * out;
    }
    const double mean = sum / static_cast<double>(points);
    const double loud =
        std::sqrt(std::max(0.0, squares / static_cast<double>(points) - mean * mean));
    // Not without end, where the curve leaves next to nothing.
    return std::min(medium_level * std::numbers::sqrt2 / 2.0 / std::max(loud, 1.0e-6), 8.0);
}

void SaturatorShape::begin(BuiltInEffect::Settings settings, std::size_t n) noexcept
    EVENFLOW_REALTIME
{
    using S = SaturatorSetting;
    drive_ = drive_gain_.of(settings[S::drive].at(n), gain_of);
    bias_ = std::clamp(settings[S::bias].at(n) * 0.01, -1.0, 1.0);
    curve_ = static_cast<std::size_t>(std::clamp(std::round(settings[S::curve].at(n)), 0.0,
                                                 static_cast<double>(ShapeCurve::count - 1)));
    const double tilt =
        tilt_gain_.of(settings[S::colour].at(n) * 0.01 * most_tilt_db, gain_of);
    if (tilt != tilt_ || tilt_step_ == 0.0) {
        tilt_ = tilt;
        // The one undoes the other: where one has its pole the other has its zero.
        const auto step_of = [this](double hz) noexcept EVENFLOW_REALTIME {
            const double g = std::tan(std::numbers::pi * tilt_hz / rate_) * hz;
            return g / (1.0 + g);
        };
        tilt_step_ = step_of(tilt);
        untilt_step_ = step_of(1.0 / tilt);
    }
    output_ = output_gain_.of(settings[S::output].at(n), gain_of);

    const bool same = settings[S::same_loudness].at(n) >= 0.5;
    if (frame_ % makeup_every == 0) {
        const std::array<double, 4> wanted{drive_, bias_, static_cast<double>(curve_),
                                           same ? 1.0 : 0.0};
        if (wanted != made_for_) {
            const bool switched = made_for_[2] != wanted[2] || made_for_[3] != wanted[3];
            made_for_ = wanted;
            makeup_.set_target(same ? makeup() : 1.0,
                               switched ? fade_frames_ : makeup_every);
        }
    }
    const bool first = frame_ == 0;
    ++frame_;
    output_ *= makeup_.next();

    for (Side& side : sides_) {
        side.shaper.aim(curve_, fade_);
        if (first) {
            side.shaper.rest_at(bias_);
        }
    }
    biased_ = sides_[0].shaper.steady(bias_);
}

double SaturatorShape::next(std::size_t side, double in) noexcept EVENFLOW_REALTIME
{
    Side& at = sides_[side];
    const double tilted = at.before.next(in, tilt_, tilt_step_);
    const double shaped = at.shaper.next(bias_ + drive_ * tilted) - biased_;
    return at.after.next(shaped, 1.0 / tilt_, untilt_step_);
}

double SaturatorShape::after(std::size_t side, double in) noexcept EVENFLOW_REALTIME
{
    double& direct = sides_[side].direct;
    direct += direct_step_ * (in - direct);
    return (in - direct) * output_;
}

void SaturatorShape::rest() noexcept EVENFLOW_REALTIME
{
    sides_ = {};
    frame_ = 0;
    makeup_ = {};
    made_for_ = {-1.0, 0.0, 0.0, 0.0};
}

} // namespace evenflow::engine
