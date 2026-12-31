// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The mixer strip's arithmetic (MIX-1..4): the strip's settings, how volume
// and pan become gains, and the ramp that carries a gain from one value to the
// next without a click. The mix itself, summing tracks into Main in 64-bit
// accumulators (SIG-4), is in the render graph.

#include <evenflow/engine/crossfader.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <limits>
#include <numbers>

namespace evenflow::engine {

// What a mixer strip is set to: a track's, and (volume only) Main's. These
// are the Project's document values; the audio thread gets them through the
// render graph.
struct MixerStrip {
    // Volume in decibels, from -infinity (silent) to +6 dB (MIX-1).
    static constexpr double min_volume_db = -std::numeric_limits<double>::infinity();
    static constexpr double max_volume_db = 6.0;
    static constexpr double default_volume_db = 0.0;
    // Pan from hard left (-1) through centre (0, the default) to hard right
    // (+1) (MIX-2).
    static constexpr double min_pan = -1.0;
    static constexpr double max_pan = 1.0;

    double volume_db = default_volume_db;
    double pan = 0.0;
    bool mute = false; // MIX-3
    bool solo = false; // MIX-4
    // A Return's: it is not silenced by another track's solo (MIX-13).
    bool solo_safe = false;
    // The side of the crossfader that it is on (XFD-1). A Layer is on none.
    CrossfadeSide side = CrossfadeSide::none;

    friend bool operator==(const MixerStrip&, const MixerStrip&) = default;
};

// The linear gain of a volume in decibels: exactly 1 at 0 dB, exactly 0 at
// -infinity. Volumes above max_volume_db are not limited here; callers clamp.
[[nodiscard]] double db_to_gain(double db) noexcept;
// The volume in decibels of a linear gain: -infinity at 0.
[[nodiscard]] double gain_to_db(double gain) noexcept;

// The volume's travel: its range as a Destination (MOD-2), from 0, silent
// (-inf dB), to 1, the top of the range (+6 dB). Offsets add to the Base
// Value's travel, which is then clamped to [0, 1] (MOD-1).
//
// The gain is the cube of the travel, scaled to reach +6 dB at the top:
// gain = max_volume_gain * travel^3 (proposed). It is exactly silent at 0, it
// rises steadily, and an Offset moves the level by about the same number of
// decibels anywhere in the upper part of the range, as a fader would. 0 dB is
// at a travel of about 0.794.
inline constexpr double max_volume_gain = 1.9952623149688795; // +6 dB

// A Send's level has the same travel, scaled to end at 0 dB (SEND-3): for it `top`,
// the gain at the top, is 1.
//
// The gain at a travel, clamped to [0, 1]; NaN is silent.
[[nodiscard]] inline double volume_gain_at(double travel, double top = max_volume_gain) noexcept
    EVENFLOW_REALTIME
{
    if (!(travel > 0.0)) {
        return 0.0;
    }
    if (travel >= 1.0) {
        return top;
    }
    return top * travel * travel * travel;
}

// The travel of a volume in decibels: the inverse of volume_gain_at(), with
// volumes above the top at 1.
[[nodiscard]] double volume_travel(double volume_db, double top = max_volume_gain) noexcept;

// The volume in decibels at a travel, clamped to [0, 1]: -inf at 0.
[[nodiscard]] double volume_db_at(double travel, double top = max_volume_gain) noexcept;

// What a pan position does to the left and right channels of a stereo signal.
struct PanGains {
    double left = 1.0;
    double right = 1.0;
};

namespace detail {

// The sine and the cosine of an angle from -pi/4 to +pi/4, to the last digits of a
// double: their Taylor series, which a compiler can work out for several at once.
[[nodiscard]] constexpr double small_sine(double x) noexcept EVENFLOW_REALTIME
{
    const double y = x * x;
    double sum = -1.0 / 1307674368000.0; // 15!
    sum = sum * y + 1.0 / 6227020800.0;
    sum = sum * y - 1.0 / 39916800.0;
    sum = sum * y + 1.0 / 362880.0;
    sum = sum * y - 1.0 / 5040.0;
    sum = sum * y + 1.0 / 120.0;
    sum = sum * y - 1.0 / 6.0;
    return x + x * y * sum;
}
[[nodiscard]] constexpr double small_cosine(double x) noexcept EVENFLOW_REALTIME
{
    const double y = x * x;
    double sum = 1.0 / 20922789888000.0; // 16!
    sum = sum * y - 1.0 / 87178291200.0;
    sum = sum * y + 1.0 / 479001600.0;
    sum = sum * y - 1.0 / 3628800.0;
    sum = sum * y + 1.0 / 40320.0;
    sum = sum * y - 1.0 / 720.0;
    sum = sum * y + 1.0 / 24.0;
    sum = sum * y - 0.5;
    return 1.0 + y * sum;
}

// The pan law between its ends, without a decision, so that a loop of it is vectorised.
[[nodiscard]] constexpr PanGains pan_gains_inside(double position) noexcept EVENFLOW_REALTIME
{
    const double off_centre = position * (std::numbers::pi / 4.0);
    const double sine = small_sine(off_centre);
    const double cosine = small_cosine(off_centre);
    return {.left = (cosine - sine) * (std::numbers::sqrt2 / 2.0),
            .right = (cosine + sine) * (std::numbers::sqrt2 / 2.0)};
}

} // namespace detail

// The pan law (MIX-2): constant power. With the pan position p from -1 to +1,
// the angle is a = (p + 1) * pi / 4, and the gains are cos(a) on the left and
// sin(a) on the right. Hard left is (1, 0) and hard right (0, 1), so a
// hard-panned side passes at unity; the centre is (1/sqrt(2), 1/sqrt(2)), 3 dB
// below either side. The power left^2 + right^2 is 1 everywhere, so a sweep
// keeps its loudness. `pan` is clamped to [-1, 1]; NaN is taken as the centre.
//
// Modulation can move the pan in every frame (MOD-13), so this is quick: worked out
// from the angle's distance from the centre's, where both series above are short.
[[nodiscard]] constexpr PanGains pan_gains(double pan) noexcept EVENFLOW_REALTIME
{
    const double position = pan == pan ? pan : 0.0;
    const auto [left, right] = detail::pan_gains_inside(position);
    // The ends are exact, so a hard-panned track is silent on the far side.
    const bool at_left = position <= MixerStrip::min_pan;
    const bool at_right = position >= MixerStrip::max_pan;
    return {.left = at_left ? 1.0 : at_right ? 0.0 : left,
            .right = at_left ? 0.0 : at_right ? 1.0 : right};
}

// A Layer's pan (STK-10): a balance. At the centre both sides pass at unity, so that a
// Layer at its defaults leaves the sound as it was (STK-2, STK-5); towards one side the
// other falls along the pan law's curve, scaled to meet it, to silence at the end.
[[nodiscard]] constexpr PanGains balance_gains(double pan) noexcept EVENFLOW_REALTIME
{
    const double position = pan == pan ? pan : 0.0;
    const PanGains law = pan_gains(position);
    return {.left = position <= 0.0 ? 1.0 : law.left * std::numbers::sqrt2,
            .right = position >= 0.0 ? 1.0 : law.right * std::numbers::sqrt2};
}

// A gain that moves to each new target along a straight line over a fixed
// number of frames, so a fader, a mute or a solo never steps the signal. It
// reaches the target exactly. The first target is taken at once.
//
// Audio thread only; trivially copyable, so a newer render graph carries it
// over from the one it replaces.
class GainRamp {
public:
    // Aims at `target`, reaching it `ramp_frames` frames from now (at once if
    // 0). Aiming at the target already aimed at changes nothing.
    void set_target(double target, std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
    {
        if (!started_) {
            started_ = true;
            current_ = target_ = target;
            return;
        }
        if (target == target_) {
            return;
        }
        target_ = target;
        if (ramp_frames == 0) {
            current_ = target;
            left_ = 0;
            return;
        }
        left_ = ramp_frames;
        step_ = (target - current_) / static_cast<double>(ramp_frames);
    }

    // The gain for the next frame.
    [[nodiscard]] double next() noexcept EVENFLOW_REALTIME
    {
        if (left_ != 0) {
            current_ += step_;
            if (--left_ == 0) {
                current_ = target_;
            }
        }
        return current_;
    }

    // Moves on `frames` frames without producing them.
    void advance(std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        if (frames >= left_) {
            left_ = 0;
            current_ = target_;
        } else {
            left_ -= frames;
            current_ += step_ * static_cast<double>(frames);
        }
    }

    // Not moving: next() keeps returning value().
    [[nodiscard]] bool settled() const noexcept { return left_ == 0; }
    [[nodiscard]] double value() const noexcept { return current_; }

private:
    double current_ = 0.0;
    double target_ = 0.0;
    double step_ = 0.0;
    std::size_t left_ = 0;
    bool started_ = false;
};

} // namespace evenflow::engine
