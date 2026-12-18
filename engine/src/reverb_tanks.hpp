// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The two tanks the reverb chooses between until a person has listened to both
// (RVB-1, RVB-3, RVB-5..7): where the sound goes round and decays.
//
// Network: eight delay lines whose outputs are mixed by a Hadamard matrix and fed
// back (a feedback delay network; Stautner & Puckette, 1982; Jot & Chaigne, 1991),
// with allpass diffusers on its input and a slow wobble of its lengths.
//
// Loop: two branches of an allpass, a delay, damping, an allpass and a delay,
// each feeding the other, so the sound goes round a figure of eight, with four
// allpass diffusers on its input (after Dattorro, "Effect Design, Part 1", JAES
// 45(9), 1997).
//
// Both take a stereo input, put out a stereo tail and decay as Decay says,
// exactly at 1 kHz; frozen, both are lossless.

#include "reverb_parts.hpp"

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace evenflow::engine::reverb {

// What the tanks take from the settings, once in a while.
struct TankSettings {
    double scale = 1.0;   // how much longer than at Size 50 %
    double density = 0.8; // 0 to 1
    Decay decay;
};

// A length in frames that glides to a whole number of frames and then holds it
// exactly, so that a frozen tank reads its lines without interpolating.
struct Length {
    double now = 1.0;
    double target = 1.0;

    void glide(double alpha) noexcept EVENFLOW_REALTIME
    {
        if (now == target) {
            return;
        }
        now += alpha * (target - now);
        if (std::abs(target - now) < 1e-4) {
            now = target;
        }
    }
};

// A slow sine, turned a frame at a time by a rotation.
struct Wobble {
    double phase = 0.0;
    double step = 0.0;
    double step_sine = 0.0;
    double step_cosine = 1.0;
    double sine = 0.0;
    double cosine = 1.0;

    void start(double hz, double rate, double at) noexcept
    {
        step = 2.0 * std::numbers::pi * hz / rate;
        step_sine = std::sin(step);
        step_cosine = std::cos(step);
        phase = at;
        sine = std::sin(phase);
        cosine = std::cos(phase);
    }
    [[nodiscard]] double next() noexcept EVENFLOW_REALTIME
    {
        const double sine_next = sine * step_cosine + cosine * step_sine;
        cosine = cosine * step_cosine - sine * step_sine;
        sine = sine_next;
        return sine;
    }
    // Back onto the circle, from the phase, so that rounding never builds up.
    void settle(std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        phase = std::fmod(phase + step * static_cast<double>(frames), 2.0 * std::numbers::pi);
        sine = std::sin(phase);
        cosine = std::cos(phase);
    }
};

class NetworkTank {
public:
    static constexpr std::size_t lines = 8;
    static constexpr std::size_t diffusers = 4;

    // UI thread.
    void allocate(double rate);
    // How far back a sound in the tank goes round once, at most, in frames.
    [[nodiscard]] double longest() const noexcept EVENFLOW_REALTIME;
    void set(const TankSettings& settings, bool at_once) noexcept EVENFLOW_REALTIME;
    void process(double left, double right, double& out_left, double& out_right) noexcept
        EVENFLOW_REALTIME;
    // Once a block, at its end.
    void settle(std::size_t frames) noexcept EVENFLOW_REALTIME;
    // The largest value written into the tank since the last call.
    [[nodiscard]] double take_loudest() noexcept EVENFLOW_REALTIME;
    void forget() noexcept EVENFLOW_REALTIME;

private:
    double rate_ = 48000.0;
    double glide_alpha_ = 0.0;
    double wobble_frames_ = 0.0; // how far the lengths wobble, at most
    double wobble_share_ = 1.0;  // 0 while frozen
    std::array<std::array<double, diffusers>, 2> gains_{}; // the diffusers'
    double loudest_ = 0.0;
    std::array<Ring, lines> lines_{};
    std::array<Length, lines> lengths_{};
    std::array<LineDecay, lines> decays_{};
    std::array<Wobble, lines> wobbles_{};
    std::array<std::array<Allpass, diffusers>, 2> diffusers_{};
    std::array<std::array<Length, diffusers>, 2> diffuser_lengths_{};
    Decay decay_{};
    double low_k_ = 0.0;
    double high_k_ = 0.0;
};

class LoopTank {
public:
    static constexpr std::size_t diffusers = 4;

    // UI thread.
    void allocate(double rate);
    [[nodiscard]] double longest() const noexcept EVENFLOW_REALTIME;
    void set(const TankSettings& settings, bool at_once) noexcept EVENFLOW_REALTIME;
    void process(double left, double right, double& out_left, double& out_right) noexcept
        EVENFLOW_REALTIME;
    void settle(std::size_t frames) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double take_loudest() noexcept EVENFLOW_REALTIME;
    void forget() noexcept EVENFLOW_REALTIME;

private:
    // One of the two branches of the figure of eight.
    struct Branch {
        Allpass wobbling;
        Ring first;
        LineDecay first_decay;
        Allpass still;
        Ring second;
        LineDecay second_decay;
        Length wobbling_length;
        Length first_length;
        Length still_length;
        Length second_length;
        Wobble wobble;
        double wobbling_gain = 0.0;
        double still_gain = 0.0;
    };

    double rate_ = 48000.0;
    double glide_alpha_ = 0.0;
    double wobble_frames_ = 0.0;
    double wobble_share_ = 1.0;
    std::array<double, diffusers> gains_{};
    double loudest_ = 0.0;
    std::array<Allpass, diffusers> diffusers_{};
    std::array<Length, diffusers> diffuser_lengths_{};
    std::array<Branch, 2> branches_{};
    // What each output tap is scaled by, so that the tail decays smoothly and
    // not a round of the loop at a time.
    std::array<std::array<double, 7>, 2> tap_gains_{};
    Decay decay_{};
    double low_k_ = 0.0;
    double high_k_ = 0.0;
};

} // namespace evenflow::engine::reverb
