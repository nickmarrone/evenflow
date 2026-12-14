// SPDX-License-Identifier: AGPL-3.0-or-later

#include "utility_effect.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

namespace {

// How long a change of a switch or of the Sides takes.
constexpr double fade_seconds = 0.01;

// What of the sides that come in goes to the left and to the right (UTL-4).
struct Sides {
    double left_of_left;
    double left_of_right;
    double right_of_left;
    double right_of_right;
};
constexpr std::array<Sides, UtilitySides::count> sides_taken{{
    {1.0, 0.0, 0.0, 1.0}, // stereo
    {1.0, 0.0, 1.0, 0.0}, // left
    {0.0, 1.0, 0.0, 1.0}, // right
    {0.0, 1.0, 1.0, 0.0}, // swapped
    {0.5, 0.5, 0.5, 0.5}, // mono
}};

} // namespace

UtilityEffect::UtilityEffect(double sample_rate)
    : fade_frames_(std::max<std::size_t>(
          1, static_cast<std::size_t>(std::lround(sample_rate * fade_seconds))))
{
}

void UtilityEffect::aim(Settings settings, std::size_t frame) noexcept EVENFLOW_REALTIME
{
    const double place = settings[UtilitySetting::sides].at(frame);
    const Sides& sides = sides_taken[std::min(static_cast<std::size_t>(std::max(place + 0.5, 0.0)),
                                              sides_taken.size() - 1)];
    const auto sign = [&](std::size_t setting) noexcept EVENFLOW_REALTIME {
        return settings[setting].at(frame) >= 0.5 ? -1.0 : 1.0;
    };
    const double left = sign(UtilitySetting::phase_left);
    const double right = sign(UtilitySetting::phase_right);
    left_.of_left.set_target(left * sides.left_of_left, fade_frames_);
    left_.of_right.set_target(left * sides.left_of_right, fade_frames_);
    right_.of_left.set_target(right * sides.right_of_left, fade_frames_);
    right_.of_right.set_target(right * sides.right_of_right, fade_frames_);
}

void UtilityEffect::process(Settings settings, double* left, double* right,
                            std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    const DestinationBlock& width = settings[UtilitySetting::width];
    const DestinationBlock& gain = settings[UtilitySetting::gain];
    const bool switches_steady = settings[UtilitySetting::sides].steady
                                 && settings[UtilitySetting::phase_left].steady
                                 && settings[UtilitySetting::phase_right].steady;
    aim(settings, 0);

    // The sum and the difference of the sides, of which the width scales the latter.
    const auto put = [&](std::size_t n, const Sides& taken, double percent,
                         double by) noexcept EVENFLOW_REALTIME {
        const double to_left = taken.left_of_left * left[n] + taken.left_of_right * right[n];
        const double to_right = taken.right_of_left * left[n] + taken.right_of_right * right[n];
        const double same = 0.5 + percent / 200.0;
        const double other = 0.5 - percent / 200.0;
        left[n] = by * (same * to_left + other * to_right);
        right[n] = by * (same * to_right + other * to_left);
    };
    if (switches_steady && left_.of_left.settled() && left_.of_right.settled()
        && right_.of_left.settled() && right_.of_right.settled()) {
        const Sides taken{left_.of_left.value(), left_.of_right.value(), right_.of_left.value(),
                          right_.of_right.value()};
        if (width.steady && gain.steady) {
            const bool neutral = taken.left_of_left == 1.0 && taken.left_of_right == 0.0
                                 && taken.right_of_left == 0.0 && taken.right_of_right == 1.0
                                 && width.value == 100.0 && gain.value == 1.0;
            for (std::size_t n = 0; !neutral && n < frames; ++n) {
                put(n, taken, width.value, gain.value);
            }
            return;
        }
        for (std::size_t n = 0; n < frames; ++n) {
            put(n, taken, width.at(n), gain.at(n));
        }
        return;
    }
    for (std::size_t n = 0; n < frames; ++n) {
        if (!switches_steady) {
            aim(settings, n);
        }
        put(n,
            {left_.of_left.next(), left_.of_right.next(), right_.of_left.next(),
             right_.of_right.next()},
            width.at(n), gain.at(n));
    }
}

void UtilityEffect::skip(Settings settings, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    aim(settings, frames - 1);
    for (GainRamp* const ramp :
         {&left_.of_left, &left_.of_right, &right_.of_left, &right_.of_right}) {
        ramp->advance(frames);
    }
}

void UtilityEffect::reset() noexcept EVENFLOW_REALTIME
{
    left_ = {};
    right_ = {};
}

std::unique_ptr<BuiltInEffect> make_built_in_effect(EffectKind kind, double sample_rate)
{
    switch (kind) {
    case EffectKind::utility: break;
    }
    return std::make_unique<UtilityEffect>(sample_rate);
}

} // namespace evenflow::engine
