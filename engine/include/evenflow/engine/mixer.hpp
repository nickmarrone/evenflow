// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The mixer strip's arithmetic (MIX-1..4): the strip's settings, how volume
// and pan become gains, and the ramp that carries a gain from one value to the
// next without a click. The mix itself, summing tracks into Main in 64-bit
// accumulators (SIG-4), is in the render graph.

#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <limits>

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

    friend bool operator==(const MixerStrip&, const MixerStrip&) = default;
};

// The linear gain of a volume in decibels: exactly 1 at 0 dB, exactly 0 at
// -infinity. Volumes above max_volume_db are not limited here; callers clamp.
[[nodiscard]] double db_to_gain(double db) noexcept;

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

// The gain at a travel, clamped to [0, 1]; NaN is silent.
[[nodiscard]] inline double volume_gain_at(double travel) noexcept EVENFLOW_REALTIME
{
    if (!(travel > 0.0)) {
        return 0.0;
    }
    if (travel >= 1.0) {
        return max_volume_gain;
    }
    return max_volume_gain * travel * travel * travel;
}

// The travel of a volume in decibels: the inverse of volume_gain_at(), with
// volumes above +6 dB at 1.
[[nodiscard]] double volume_travel(double volume_db) noexcept;

// The volume in decibels at a travel, clamped to [0, 1]: -inf at 0.
[[nodiscard]] double volume_db_at(double travel) noexcept;

// What a pan position does to the left and right channels of a stereo signal.
struct PanGains {
    double left = 1.0;
    double right = 1.0;
};

// The pan law (MIX-2): constant power. With the pan position p from -1 to +1,
// the angle is a = (p + 1) * pi / 4, and the gains are cos(a) on the left and
// sin(a) on the right. Hard left is (1, 0) and hard right (0, 1), so a
// hard-panned side passes at unity; the centre is (1/sqrt(2), 1/sqrt(2)), 3 dB
// below either side. The power left^2 + right^2 is 1 everywhere, so a sweep
// keeps its loudness. `pan` is clamped to [-1, 1]; NaN is taken as the centre.
[[nodiscard]] PanGains pan_gains(double pan) noexcept;

// Whether a track is silent: muted (MIX-3), or not soloed while some track is
// (MIX-4). Mute wins over solo.
[[nodiscard]] constexpr bool silenced(bool mute, bool solo, bool any_solo) noexcept
{
    return mute || (any_solo && !solo);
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

    // Multiplies where it is, where it is going and how fast by `factor`, as
    // when a gain it held is split off into another (a factor of 0 holds it
    // at silence).
    void scale(double factor) noexcept EVENFLOW_REALTIME
    {
        current_ *= factor;
        target_ *= factor;
        step_ *= factor;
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
