// SPDX-License-Identifier: AGPL-3.0-or-later

#include "reverb_tank.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine::reverb {

namespace {

constexpr double glide_ninety_seconds = 0.1;
constexpr double longest_scale = 2.0; // Size 100 %
constexpr double tiny = 1e-25;        // far below -120 dBFS, but above subnormals

[[nodiscard]] double glide_alpha(double rate)
{
    return 1.0 - std::pow(0.1, 1.0 / (rate * glide_ninety_seconds));
}

[[nodiscard]] double flushed(double value) noexcept EVENFLOW_REALTIME
{
    return std::abs(value) < tiny ? 0.0 : value;
}

// An allpass's gain, but no more than lets its own ringing die away within the
// tank's decay time: otherwise a short Decay would ring on in the allpass.
[[nodiscard]] double allpass_gain(double gain, double frames, const Decay& decay,
                                  double rate) noexcept EVENFLOW_REALTIME
{
    return std::min(gain, decay_gain(frames * (1.0 - decay.frozen), decay.seconds, rate));
}

[[nodiscard]] double corner_k(double hz, double rate) noexcept EVENFLOW_REALTIME
{
    return std::tan(std::numbers::pi * std::min(hz, 0.45 * rate) / rate);
}

// The lines' lengths at Size 50 %, in milliseconds: no two share a factor that
// would line their echoes up.
constexpr std::array<double, NetworkTank::lines> network_ms{
    {23.3, 28.9, 33.7, 39.1, 44.3, 50.9, 57.1, 64.9}};
constexpr std::array<double, NetworkTank::lines> network_wobble_hz{
    {0.31, 0.37, 0.43, 0.53, 0.59, 0.67, 0.73, 0.83}};
constexpr double network_wobble_ms = 0.25;
// The input diffusers, in milliseconds, per side.
constexpr std::array<std::array<double, NetworkTank::diffusers>, 2> network_diffuser_ms{{
    {{4.7, 3.6, 12.7, 9.3}},
    {{5.3, 3.1, 11.9, 8.9}},
}};
constexpr std::array<double, NetworkTank::diffusers> diffuser_gains{{0.75, 0.75, 0.625, 0.625}};
// Rows of the Hadamard matrix of order 8: the left input goes into the lines by
// one, the right by another, and the two outputs come out by two more, so that
// even a mono input comes out as two different sides (RVB-5).
constexpr std::array<double, NetworkTank::lines> input_left{{1, -1, -1, 1, 1, -1, -1, 1}};
constexpr std::array<double, NetworkTank::lines> input_right{{1, -1, 1, -1, -1, 1, -1, 1}};
constexpr std::array<double, NetworkTank::lines> output_left{{1, -1, 1, -1, 1, -1, 1, -1}};
constexpr std::array<double, NetworkTank::lines> output_right{{1, 1, -1, -1, 1, 1, -1, -1}};
constexpr double network_input = 0.5;
constexpr double network_output = 0.35;

// The Hadamard matrix of order 8, scaled to be orthogonal: lossless, and every
// line feeds every other.
void hadamard(std::array<double, NetworkTank::lines>& values) noexcept EVENFLOW_REALTIME
{
    for (std::size_t half = 1; half < NetworkTank::lines; half *= 2) {
        for (std::size_t start = 0; start < NetworkTank::lines; start += 2 * half) {
            for (std::size_t i = start; i < start + half; ++i) {
                const double a = values[i];
                const double b = values[i + half];
                values[i] = a + b;
                values[i + half] = a - b;
            }
        }
    }
    const double scale = 1.0 / std::sqrt(static_cast<double>(NetworkTank::lines));
    for (double& value : values) {
        value *= scale;
    }
}

} // namespace

void NetworkTank::allocate(double rate)
{
    rate_ = rate;
    glide_alpha_ = glide_alpha(rate);
    wobble_frames_ = network_wobble_ms * rate / 1000.0;
    for (std::size_t i = 0; i < lines; ++i) {
        const double longest = network_ms[i] * longest_scale * rate / 1000.0 + wobble_frames_;
        lines_[i].allocate(static_cast<std::size_t>(std::ceil(longest)) + 2);
        wobbles_[i].start(network_wobble_hz[i], rate,
                          std::numbers::pi * static_cast<double>(i) / 4.0);
    }
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t i = 0; i < diffusers; ++i) {
            const double length = std::round(network_diffuser_ms[side][i] * rate / 1000.0);
            diffuser_lengths_[side][i] = {.now = length, .target = length};
            diffusers_[side][i].allocate(static_cast<std::size_t>(length) + 2);
        }
    }
}

double NetworkTank::longest() const noexcept EVENFLOW_REALTIME
{
    double line = 0.0;
    for (const Length& length : lengths_) {
        line = std::max({line, length.now, length.target});
    }
    double diffusion = 0.0;
    for (const auto& side : diffuser_lengths_) {
        double total = 0.0;
        for (const Length& length : side) {
            total += length.now;
        }
        diffusion = std::max(diffusion, total);
    }
    return line + wobble_frames_ + diffusion;
}

void NetworkTank::set(const TankSettings& settings, bool at_once) noexcept EVENFLOW_REALTIME
{
    for (std::size_t i = 0; i < lines; ++i) {
        lengths_[i].target = std::max(2.0, std::round(network_ms[i] * settings.scale * rate_ / 1000.0));
        if (at_once) {
            lengths_[i].now = lengths_[i].target;
        }
    }
    decay_ = settings.decay;
    low_k_ = corner_k(decay_.low_corner, rate_);
    high_k_ = corner_k(decay_.high_corner, rate_);
    for (std::size_t i = 0; i < lines; ++i) {
        decays_[i].set(decay_, lengths_[i].now, rate_, low_k_, high_k_);
    }
    wobble_share_ = 1.0 - decay_.frozen;
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t i = 0; i < diffusers; ++i) {
            gains_[side][i] = allpass_gain(settings.density * diffuser_gains[i],
                                           diffuser_lengths_[side][i].now, decay_, rate_);
        }
    }
}

void NetworkTank::process(double left, double right, double& out_left,
                          double& out_right) noexcept EVENFLOW_REALTIME
{
    std::array<double, 2> input{left, right};
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t i = 0; i < diffusers; ++i) {
            input[side] = diffusers_[side][i].process(input[side], diffuser_lengths_[side][i].now,
                                                      gains_[side][i]);
        }
    }
    std::array<double, lines> outs{};
    std::array<double, lines> back{};
    for (std::size_t i = 0; i < lines; ++i) {
        lengths_[i].glide(glide_alpha_);
        const double wobble = wobble_share_ * wobble_frames_ * wobbles_[i].next();
        outs[i] = lines_[i].read_smooth(lengths_[i].now - 1.0 + wobble);
        back[i] = decays_[i].process(outs[i]);
    }
    hadamard(back);
    double left_sum = 0.0;
    double right_sum = 0.0;
    for (std::size_t i = 0; i < lines; ++i) {
        const double written = flushed(
            back[i] + network_input * (input_left[i] * input[0] + input_right[i] * input[1]));
        lines_[i].write(written);
        loudest_ = std::max(loudest_, std::abs(written));
        left_sum += output_left[i] * outs[i];
        right_sum += output_right[i] * outs[i];
    }
    out_left = network_output * left_sum;
    out_right = network_output * right_sum;
}

void NetworkTank::settle(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    for (Wobble& wobble : wobbles_) {
        wobble.settle(frames);
    }
}

double NetworkTank::take_loudest() noexcept EVENFLOW_REALTIME
{
    const double loudest = loudest_;
    loudest_ = 0.0;
    return loudest;
}

void NetworkTank::forget() noexcept EVENFLOW_REALTIME
{
    for (Ring& line : lines_) {
        line.forget();
    }
    for (LineDecay& decay : decays_) {
        decay.forget();
    }
    for (auto& side : diffusers_) {
        for (Allpass& diffuser : side) {
            diffuser.forget();
        }
    }
    loudest_ = 0.0;
}

} // namespace evenflow::engine::reverb
