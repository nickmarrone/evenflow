// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The reverb's tank (RVB-1, RVB-3, RVB-5..7): where the sound goes round and
// decays. Sixteen delay lines, each with an allpass after it, whose outputs are
// mixed by a Hadamard matrix and fed back (a feedback delay network; Stautner &
// Puckette, 1982; Jot & Chaigne, 1991), with allpass diffusers on its input. It
// takes a stereo input, puts out a stereo tail and decays as Decay says, exactly
// at 1 kHz; frozen, it is lossless. Chosen by ear over a figure-of-eight loop of
// allpasses (#242, docs/adr/0017-reverb-tank-a-feedback-delay-network.md).
//
// So that no partial stands out of a long tail (RVB-9), two things in it never
// stand still. The lengths wobble slowly, and pairs of lines are turned into each
// other by angles that swing slowly (a time-varying feedback matrix; Schlecht &
// Habets, 2015). A turn loses nothing, so it goes on while the tank is frozen,
// further than before, when the lengths have to hold still.

#include "reverb_parts.hpp"

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace evenflow::engine::reverb {

// What the tank takes from the settings, once in a while.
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

// A phase that goes round slowly, moved on once a chunk of frames.
struct Slow {
    double phase = 0.0;
    double step = 0.0; // radians a frame

    void start(double hz, double rate, double at) noexcept
    {
        step = 2.0 * std::numbers::pi * hz / rate;
        phase = at;
    }
    void pass(std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        phase = std::fmod(phase + step * static_cast<double>(frames), 2.0 * std::numbers::pi);
    }
};

class NetworkTank {
public:
    static constexpr std::size_t lines = 16;
    static constexpr std::size_t pairs = lines / 2;
    static constexpr std::size_t diffusers = 4;

    // UI thread.
    void allocate(double rate);
    // How far back a sound in the tank goes round once, at most, in frames.
    [[nodiscard]] double longest() const noexcept EVENFLOW_REALTIME;
    // For the next `frames` frames, which process() is then called for.
    void set(const TankSettings& settings, std::size_t frames, bool at_once) noexcept
        EVENFLOW_REALTIME;
    void process(double left, double right, double& out_left, double& out_right) noexcept
        EVENFLOW_REALTIME;
    // The largest value written into the tank since the last call.
    [[nodiscard]] double take_loudest() noexcept EVENFLOW_REALTIME;
    void forget() noexcept EVENFLOW_REALTIME;

private:
    using PerLine = std::array<double, lines>;
    using PerPair = std::array<double, pairs>;
    // The first-order shelves of every line, side by side.
    struct Shelves {
        PerLine b0{};
        PerLine b1{};
        PerLine a1{};
        PerLine state{};

        void set(std::size_t line, const Shelf& shelf) noexcept EVENFLOW_REALTIME;
        void process(PerLine& values) noexcept EVENFLOW_REALTIME;
    };
    // Values that go in a straight line from chunk to chunk.
    template <typename Values>
    struct Ramp {
        Values now{};
        Values step{};
    };

    void set_decay(const Decay& decay) noexcept EVENFLOW_REALTIME;
    void move(std::size_t frames, bool at_once) noexcept EVENFLOW_REALTIME;

    double rate_ = 48000.0;
    double glide_alpha_ = 0.0;
    double wobble_frames_ = 0.0; // how far the lengths wobble, at most
    std::array<std::array<double, diffusers>, 2> gains_{}; // the diffusers'
    double loudest_ = 0.0;
    std::array<Ring, lines> lines_{};
    std::array<Length, lines> lengths_{};
    std::array<std::array<Slow, 2>, lines> wobbles_{};
    Ramp<PerLine> wobble_{}; // in frames
    std::array<Ring, lines> allpasses_{};
    std::array<std::size_t, lines> allpass_lengths_{};
    PerLine allpass_loss_{}; // what a pass through an allpass's delay leaves
    PerLine line_loss_{};    // and through the line, but for the shelves
    double output_gain_ = 0.0;
    Shelves low_{};
    Shelves high_{};
    std::array<Slow, pairs> turns_{};
    Ramp<PerPair> cosine_{};
    Ramp<PerPair> sine_{};
    std::array<std::array<Allpass, diffusers>, 2> diffusers_{};
    std::array<std::array<Length, diffusers>, 2> diffuser_lengths_{};
    Decay decay_{};
    PerLine decay_lengths_{}; // the lengths the decay was last worked out for
    bool decay_known_ = false;
};

} // namespace evenflow::engine::reverb
