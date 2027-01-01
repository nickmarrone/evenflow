// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The saturator (SAT-1, SAT-2): a tilt, the drive, a curve about a middle that Bias moves, the
// tilt undone, and what Same Loudness makes up for.

#include "oversampled_effect.hpp"
#include "remembered.hpp"
#include "shaper.hpp"

#include <array>
#include <cstddef>

namespace evenflow::engine {

class SaturatorShape {
public:
    static constexpr std::size_t quality = SaturatorSetting::quality;
    static constexpr std::size_t mix = SaturatorSetting::mix;

    SaturatorShape(double sample_rate, std::size_t times);

    void begin(BuiltInEffect::Settings settings, std::size_t n) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double next(std::size_t side, double in) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double after(std::size_t side, double in) noexcept EVENFLOW_REALTIME;
    void rest() noexcept EVENFLOW_REALTIME;

private:
    // Turns the highs up as far as the lows down, about the middle of its range. With the
    // opposite gain it undoes that.
    struct Tilt {
        double low = 0.0;
        [[nodiscard]] double next(double in, double gain, double step) noexcept
            EVENFLOW_REALTIME;
    };
    struct Side {
        Tilt before{};
        Tilt after{};
        Shaper shaper{};
        double direct = 0.0; // the direct voltage so far
    };
    // The gain that gives a sine of medium level the loudness it came with.
    [[nodiscard]] double makeup() const noexcept EVENFLOW_REALTIME;

    double rate_;
    std::size_t fade_;        // of a curve, in samples
    std::size_t fade_frames_; // of a switch
    double direct_step_;
    std::array<Side, 2> sides_{};
    std::size_t frame_ = 0;

    double drive_ = 1.0;
    double bias_ = 0.0;
    double biased_ = 0.0; // what the curve makes of silence
    std::size_t curve_ = 0;
    double tilt_ = 1.0;
    double tilt_step_ = 0.0;
    double untilt_step_ = 0.0;
    double output_ = 1.0;
    GainRamp makeup_{};
    Remembered drive_gain_{};
    Remembered tilt_gain_{};
    Remembered output_gain_{};
    // What the last make-up was worked out for.
    std::array<double, 4> made_for_{-1.0, 0.0, 0.0, 0.0};
};

using SaturatorEffect = OversampledEffect<SaturatorShape>;

} // namespace evenflow::engine
