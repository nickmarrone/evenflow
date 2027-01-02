// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The circuits of the Classic Filter (CLF-11 to CLF-15), both sides at once: trapezoidal
// integrators in a loop that is solved at once (V. Zavalishin, "The Art of VA Filter Design"),
// with the saturating stages of A. Huovilainen, "Non-linear digital implementation of the Moog
// ladder filter", DAFx 2004. What saturates is a gain that goes by the sample that is about to
// come, guessed from the last two. That is as good here as solving for it in several rounds,
// and costs half as much.
//
// `g` is the tangent of pi times the frequency over the sample rate.

#include <evenflow/engine/realtime.hpp>

#include "both_sides.hpp"

#include <array>
#include <cmath>
#include <cstddef>

namespace evenflow::engine {

// What a soft saturation leaves of a level, as a gain: 1 for a quiet one, and never more out
// than 1. Close to tanh(x) / x, without its cost.
[[nodiscard]] inline Both gain_left(Both x) noexcept EVENFLOW_REALTIME
{
    const Both square = x * x;
    return 1.0 / root(root(1.0 + square * (4.0 / 3.0 + square)));
}

// Four low passes in a row, the last fed back to the first.
class FourPoles {
public:
    enum class Kind {
        ladder,     // CLF-11: what goes into a stage and what it holds saturate
        smooth,     // CLF-14: as that, later, and it makes up for the bass it loses
        four_stage, // CLF-15: the difference between the two saturates, and the feedback
    };
    // It sings from this feedback on.
    static constexpr double sings_from = 4.0;

    explicit FourPoles(Kind kind) noexcept : kind_(kind) {}

    // What to multiply `g` by. A ladder that sings is loud in its own stages, which makes them
    // slower: by this much, whatever its frequency (CLF-4).
    [[nodiscard]] static Both tuning(Kind kind, Both feedback) noexcept EVENFLOW_REALTIME
    {
        const double slower = kind == Kind::four_stage ? 0.048 : 0.05;
        return feedback.each([slower](double back) noexcept EVENFLOW_REALTIME {
            return 1.0 + slower * std::fmax(back - sings_from, 0.0);
        });
    }

    // `compensation`, from 0 to 1: how much of the lost bass is made up for.
    [[nodiscard]] Both next(Both in, Both g, Both feedback, double compensation) noexcept
        EVENFLOW_REALTIME
    {
        const bool differences = kind_ == Kind::four_stage;
        const double scale = kind_ == Kind::smooth ? 0.5 : 1.0;
        const double made_up = kind_ == Kind::smooth ? 1.0 : compensation;
        std::array<Both, 4> guess{};
        for (std::size_t n = 0; n < 4; ++n) {
            guess[n] = 2.0 * out_[n] - before_[n];
        }
        const Both entry = 2.0 * entry_ - entry_before_;
        const Both back =
            differences ? feedback * gain_left(feedback / feedback_limit * guess[3]) : feedback;

        // Each stage's output is `slope` times what enters the first, and `rest`.
        std::array<Both, 4> slopes{};
        std::array<Both, 4> rests{};
        Both slope(1.0);
        Both rest(0.0);
        Both earlier = entry;
        Both into = differences ? Both(0.0) : g * gain_left(scale * earlier);
        for (std::size_t n = 0; n < 4; ++n) {
            Both held = g * gain_left(scale * (differences ? earlier - guess[n] : guess[n]));
            const Both taken = differences ? held : into;
            const Both share = 1.0 / (1.0 + held);
            slope = taken * share * slope;
            rest = share * (state_[n] + taken * rest);
            slopes[n] = slope;
            rests[n] = rest;
            into = held;
            earlier = guess[n];
        }
        entry_before_ = entry_;
        entry_ = ((1.0 + made_up * feedback) * in - back * rest) / (1.0 + back * slope);
        before_ = out_;
        for (std::size_t n = 0; n < 4; ++n) {
            out_[n] = slopes[n] * entry_ + rests[n];
            state_[n] = 2.0 * out_[n] - state_[n];
        }
        return out_[3];
    }

    void rest() noexcept EVENFLOW_REALTIME { *this = FourPoles(kind_); }

private:
    // Low, so that what sings stays quiet in the stages, which would put it out of tune.
    static constexpr double feedback_limit = 1.0;

    Kind kind_;
    std::array<Both, 4> state_{};
    std::array<Both, 4> out_{};
    std::array<Both, 4> before_{};
    Both entry_{};
    Both entry_before_{};
};

// Two poles that give a low, a band and a high pass at once (CLF-12, CLF-13).
class TwoPoles {
public:
    struct Out {
        Both low;
        Both band;
        Both high;
    };
    // `damping` is 1 / Q. `feedback` takes from it, and diodes limit what comes back: above
    // `damping` it sings.
    [[nodiscard]] Out next(Both in, double g, double damping, Both feedback) noexcept
        EVENFLOW_REALTIME
    {
        const Both guess = 2.0 * band_ - before_;
        const Both left = damping - feedback * gain_left(guess / diodes);
        before_ = band_;
        band_ = (first_ + g * (in - second_)) / (1.0 + g * (g + left));
        const Both low = second_ + g * band_;
        first_ = 2.0 * band_ - first_;
        second_ = 2.0 * low - second_;
        return {low, band_, in - left * band_ - low};
    }

    void rest() noexcept EVENFLOW_REALTIME { *this = {}; }

private:
    static constexpr double diodes = 0.7; // the level at which they conduct

    Both first_{};
    Both second_{};
    Both band_{};
    Both before_{};
};

// A light-dependent resistor and its lamp (CLF-16): how open it is, from 0 to 1. It opens in
// about 10 ms and closes as 1 / (1 + t)^2 does: fast at first, and ever slower.
class Light {
public:
    explicit Light(double rate) noexcept : rate_(rate), opens_(1.0 - std::exp(-3.0 / (0.01 * rate)))
    {
    }

    // `decay`: in how many seconds it closes by 90 %.
    [[nodiscard]] double next(double open, double decay) noexcept EVENFLOW_REALTIME
    {
        if (open >= at_) {
            at_ += opens_ * (open - at_);
        } else {
            constexpr double until_a_tenth = 2.1622776601683795; // the root of 10, less 1
            const double speed = 2.0 * until_a_tenth / (decay * rate_);
            // The last of it goes as well, in a time that has an end.
            at_ = std::fmax(open, at_ - speed * (at_ * std::sqrt(at_) + 1.0e-4));
        }
        return at_;
    }
    void rest_at(double open) noexcept EVENFLOW_REALTIME { at_ = open; }

private:
    double rate_;
    double opens_;
    double at_ = 0.0;
};

// One low pass of 6 dB per octave.
class OnePole {
public:
    [[nodiscard]] Both next(Both in, double g) noexcept EVENFLOW_REALTIME
    {
        const Both out = (state_ + g * in) / (1.0 + g);
        state_ = 2.0 * out - state_;
        return out;
    }
    void rest() noexcept EVENFLOW_REALTIME { state_ = {}; }

private:
    Both state_{};
};

} // namespace evenflow::engine
