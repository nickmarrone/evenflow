// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The circuits of the Classic Filter (CLF-11 to CLF-20), both sides at once: trapezoidal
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

// The same with a harder corner: what is below the limit stays as it is for longer.
[[nodiscard]] inline Both gain_left_hard(Both x) noexcept EVENFLOW_REALTIME
{
    const Both square = x * x;
    const Both fourth = square * square;
    return 1.0 / root(root(1.0 + fourth));
}

// Two poles whose parts are themselves far from ideal (CLF-18 to CLF-20).
class RoughPoles {
public:
    enum class Kind {
        howl, // CLF-18: the more current flows, the better its diodes conduct, and the faster it is
        raw,  // CLF-19: its amplifiers can follow only so fast, and its resonance clips hard
        grit, // CLF-20: each part rounds off one half of a wave earlier than the other
    };

    explicit RoughPoles(Kind kind) noexcept : kind_(kind) {}

    // What to multiply `g` by, as with FourPoles::tuning().
    [[nodiscard]] static Both tuning(Kind kind, Both feedback) noexcept EVENFLOW_REALTIME
    {
        return feedback.each([kind](double back) noexcept EVENFLOW_REALTIME {
            const double over = std::fmax(back - 2.0, 0.0);
            return kind == Kind::howl ? 1.0 / (1.0 + over * (2.668 - 4.19 * over))
                                      : 1.0 + over * (0.1 + 0.2 * over);
        });
    }

    // As TwoPoles::next().
    [[nodiscard]] TwoPoles::Out next(Both in, Both g, double damping, Both feedback) noexcept
        EVENFLOW_REALTIME
    {
        const Both band = 2.0 * band_ - band_before_;
        const Both high = 2.0 * high_ - high_before_;
        Both first = g;
        Both second = g;
        Both left = damping - feedback;
        switch (kind_) {
        case Kind::howl:
            first = g * conducts(high);
            second = g * conducts(band);
            left = damping - feedback * gain_left(band / howls_at);
            break;
        case Kind::raw:
            first = g * gain_left_hard(high / follows);
            second = g * gain_left_hard(band / follows);
            left = damping - feedback * gain_left_hard(band);
            break;
        case Kind::grit:
            in = in * uneven(in); // the amplifier that adds up what comes in
            first = g * uneven(high);
            second = g * uneven(band);
            break;
        }
        band_before_ = band_;
        high_before_ = high_;
        // band = first_ + first * high, low = second_ + second * band, high = in - left * band - low.
        high_ = (in - second_ - (left + second) * first_) / (1.0 + first * (left + second));
        band_ = first_ + first * high_;
        const Both low = second_ + second * band_;
        first_ = 2.0 * band_ - first_;
        second_ = 2.0 * low - second_;
        return {low, band_, high_};
    }

    void rest() noexcept EVENFLOW_REALTIME { *this = RoughPoles(kind_); }

private:
    static constexpr double howls_at = 0.7;
    static constexpr double follows = 1.5;

    // From 1 for a quiet sound up to 2 for a loud one: a frequency up to an octave higher.
    [[nodiscard]] static Both conducts(Both across) noexcept EVENFLOW_REALTIME
    {
        const Both square = 4.0 * across * across;
        return 1.0 + square / (1.0 + square);
    }
    [[nodiscard]] static Both uneven(Both x) noexcept EVENFLOW_REALTIME
    {
        // Steeper for what is above 0 than below it, and without a corner where they meet.
        const Both size = root(x * x + 0.01);
        return gain_left(x * (0.75 + 0.4 * x / size));
    }

    Kind kind_;
    Both first_{};
    Both second_{};
    Both band_{};
    Both band_before_{};
    Both high_{};
    Both high_before_{};
};

// Four poles of diodes that load each other, the last with half the capacitor (CLF-17). The
// current between two of them goes by the difference, and saturates.
class DiodePoles {
public:
    // It sings from 17 on.
    static constexpr double most_feedback = 16.0;
    // What to multiply `g` by for the peak to be at the frequency with the most feedback. By
    // themselves the poles have it lower, at 0.69 of it.
    static constexpr double peak_at_frequency = 1.4453;

    // As FourPoles::next().
    [[nodiscard]] Both next(Both in, double g, double feedback, double compensation) noexcept
        EVENFLOW_REALTIME
    {
        std::array<Both, 5> guess{2.0 * entry_ - entry_before_};
        for (std::size_t n = 0; n < 4; ++n) {
            guess[n + 1] = 2.0 * out_[n] - before_[n];
        }
        // What goes from each to the next, of the difference.
        std::array<Both, 4> flows{};
        for (std::size_t n = 0; n < 4; ++n) {
            flows[n] = 0.5 * g * gain_left(0.5 * (guess[n] - guess[n + 1]));
        }
        // From the last back to the first, each is `share` times the one before it, and `rest`.
        std::array<Both, 4> shares{};
        std::array<Both, 4> rests{};
        const Both last = 1.0 / (1.0 + 2.0 * flows[3]);
        shares[3] = 2.0 * flows[3] * last;
        rests[3] = state_[3] * last;
        for (std::size_t n = 3; n-- > 0;) {
            const Both part = 1.0 / (1.0 + flows[n] + flows[n + 1] * (1.0 - shares[n + 1]));
            shares[n] = flows[n] * part;
            rests[n] = (state_[n] + flows[n + 1] * rests[n + 1]) * part;
        }
        Both slope(1.0);
        Both rest(0.0);
        for (std::size_t n = 0; n < 4; ++n) {
            rest = shares[n] * rest + rests[n];
            slope = shares[n] * slope;
        }
        entry_before_ = entry_;
        entry_ = ((1.0 + compensation * feedback) * in - feedback * rest) / (1.0 + feedback * slope);
        before_ = out_;
        Both earlier = entry_;
        for (std::size_t n = 0; n < 4; ++n) {
            out_[n] = shares[n] * earlier + rests[n];
            state_[n] = 2.0 * out_[n] - state_[n];
            earlier = out_[n];
        }
        return out_[3];
    }

    void rest() noexcept EVENFLOW_REALTIME { *this = {}; }

private:
    std::array<Both, 4> state_{};
    std::array<Both, 4> out_{};
    std::array<Both, 4> before_{};
    Both entry_{};
    Both entry_before_{};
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
