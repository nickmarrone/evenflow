// SPDX-License-Identifier: AGPL-3.0-or-later

#include "reverb_tanks.hpp"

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

// --- Network ------------------------------------------------------------------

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

// --- Loop ---------------------------------------------------------------------

// The lengths of the loop as published, in frames at 29761 Hz.
constexpr double loop_rate = 29761.0;
constexpr std::array<double, LoopTank::diffusers> loop_diffusers{{142, 107, 379, 277}};
struct BranchLengths {
    double wobbling;
    double first;
    double still;
    double second;

    [[nodiscard]] constexpr double total() const noexcept
    {
        return wobbling + first + still + second;
    }
};
constexpr std::array<BranchLengths, 2> loop_branches{{
    {.wobbling = 672, .first = 4453, .still = 1800, .second = 3720},
    {.wobbling = 908, .first = 4217, .still = 2656, .second = 3163},
}};
// Its Size 50 %, against the published lengths.
constexpr double loop_scale = 0.6;
constexpr double loop_wobble = 16.0; // frames at 29761 Hz
constexpr std::array<double, 2> loop_wobble_hz{{0.71, 0.93}};
constexpr double wobbling_gain = 0.5;
constexpr double still_gain = 0.35;
constexpr double loop_output = 0.6;

// Where each side's output taps the two branches, in frames at 29761 Hz, with
// their signs: branch, part (0 first delay, 1 still allpass, 2 second delay),
// age.
struct Tap {
    std::size_t branch;
    std::size_t part;
    double age;
    double sign;
};
constexpr std::array<std::array<Tap, 7>, 2> loop_taps{{
    {{{1, 0, 266, 1},
      {1, 0, 2974, 1},
      {1, 1, 1913, -1},
      {1, 2, 1996, 1},
      {0, 0, 1990, -1},
      {0, 1, 187, -1},
      {0, 2, 1066, -1}}},
    {{{0, 0, 353, 1},
      {0, 0, 3627, 1},
      {0, 1, 1228, -1},
      {0, 2, 2673, 1},
      {1, 0, 2111, -1},
      {1, 1, 335, -1},
      {1, 2, 121, -1}}},
}};

} // namespace

// --- Network ------------------------------------------------------------------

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

// --- Loop ---------------------------------------------------------------------

void LoopTank::allocate(double rate)
{
    rate_ = rate;
    glide_alpha_ = glide_alpha(rate);
    const double frames = rate / loop_rate;
    wobble_frames_ = loop_wobble * frames;
    for (std::size_t i = 0; i < diffusers; ++i) {
        const double length = std::round(loop_diffusers[i] * frames);
        diffuser_lengths_[i] = {.now = length, .target = length};
        diffusers_[i].allocate(static_cast<std::size_t>(length) + 2);
    }
    const double most = loop_scale * longest_scale * frames;
    for (std::size_t b = 0; b < 2; ++b) {
        Branch& branch = branches_[b];
        const BranchLengths& base = loop_branches[b];
        branch.wobbling.allocate(
            static_cast<std::size_t>(std::ceil(base.wobbling * most + wobble_frames_)) + 2);
        branch.first.allocate(static_cast<std::size_t>(std::ceil(base.first * most)) + 2);
        branch.still.allocate(static_cast<std::size_t>(std::ceil(base.still * most)) + 2);
        branch.second.allocate(static_cast<std::size_t>(std::ceil(base.second * most)) + 2);
        branch.wobble.start(loop_wobble_hz[b], rate, std::numbers::pi * static_cast<double>(b) / 2.0);
    }
}

double LoopTank::longest() const noexcept EVENFLOW_REALTIME
{
    double total = wobble_frames_ * 2.0;
    for (const Length& length : diffuser_lengths_) {
        total += length.now;
    }
    for (const Branch& branch : branches_) {
        for (const Length* length : {&branch.wobbling_length, &branch.first_length,
                                     &branch.still_length, &branch.second_length}) {
            total += std::max(length->now, length->target);
        }
    }
    return total;
}

void LoopTank::set(const TankSettings& settings, bool at_once) noexcept EVENFLOW_REALTIME
{
    // A round of a branch never takes longer than half the decay
    // time: a loop much longer than its decay is heard as separate echoes, and
    // its tail no longer follows the decay it was given.
    double frames = loop_scale * settings.scale * rate_ / loop_rate;
    const double longest_branch =
        std::max(loop_branches[0].total(), loop_branches[1].total()) * frames;
    frames *= std::min(1.0, 0.5 * settings.decay.seconds * rate_ / longest_branch);
    for (std::size_t b = 0; b < 2; ++b) {
        Branch& branch = branches_[b];
        const BranchLengths& base = loop_branches[b];
        const auto aim = [frames, at_once](Length& length, double published) noexcept
                             EVENFLOW_REALTIME {
                                 length.target = std::max(2.0, std::round(published * frames));
                                 if (at_once) {
                                     length.now = length.target;
                                 }
                             };
        aim(branch.wobbling_length, base.wobbling);
        aim(branch.first_length, base.first);
        aim(branch.still_length, base.still);
        aim(branch.second_length, base.second);
    }
    decay_ = settings.decay;
    low_k_ = corner_k(decay_.low_corner, rate_);
    high_k_ = corner_k(decay_.high_corner, rate_);
    wobble_share_ = 1.0 - decay_.frozen;
    // Spreading the input takes tens of milliseconds, which a short decay
    // cannot spare: below 0.6 s the diffusers give way in proportion.
    const double spread = settings.density * std::min(1.0, decay_.seconds / 0.6);
    for (std::size_t i = 0; i < diffusers; ++i) {
        gains_[i] = allpass_gain(spread * diffuser_gains[i], diffuser_lengths_[i].now,
                                 decay_, rate_);
    }
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t k = 0; k < loop_taps[side].size(); ++k) {
            const Tap& tap = loop_taps[side][k];
            const Branch& branch = branches_[tap.branch];
            const BranchLengths& base = loop_branches[tap.branch];
            // How far the sound at the tap has come since its segment's decay.
            const double come = tap.part == 0
                                    ? branch.wobbling_length.now
                                          + tap.age * branch.first_length.now / base.first
                                : tap.part == 1
                                    ? tap.age * branch.still_length.now / base.still
                                    : branch.still_length.now
                                          + tap.age * branch.second_length.now / base.second;
            tap_gains_[side][k] = decay_gain(come * (1.0 - decay_.frozen), decay_.seconds, rate_);
        }
    }
    for (Branch& branch : branches_) {
        branch.wobbling_gain =
            allpass_gain(wobbling_gain, branch.wobbling_length.now, decay_, rate_);
        branch.still_gain = allpass_gain(still_gain, branch.still_length.now, decay_, rate_);
        // An allpass in the loop holds the sound longer than a delay of its
        // length, about 1 / (1 - g^2 / 2) times as long (measured), and the tail decays as
        // though the loop were that much longer.
        const auto held = [](double length, double gain) noexcept EVENFLOW_REALTIME {
            return length / (1.0 - 0.5 * gain * gain);
        };
        branch.first_decay.set(
            decay_, held(branch.wobbling_length.now, branch.wobbling_gain) + branch.first_length.now,
            rate_, low_k_, high_k_);
        branch.second_decay.set(
            decay_, held(branch.still_length.now, branch.still_gain) + branch.second_length.now,
            rate_, low_k_, high_k_);
    }
}

void LoopTank::process(double left, double right, double& out_left,
                       double& out_right) noexcept EVENFLOW_REALTIME
{
    double input = 0.5 * (left + right);
    for (std::size_t i = 0; i < diffusers; ++i) {
        input = diffusers_[i].process(input, diffuser_lengths_[i].now, gains_[i]);
    }
    std::array<double, 2> ends{};
    for (std::size_t b = 0; b < 2; ++b) {
        Branch& branch = branches_[b];
        branch.wobbling_length.glide(glide_alpha_);
        branch.first_length.glide(glide_alpha_);
        branch.still_length.glide(glide_alpha_);
        branch.second_length.glide(glide_alpha_);
        ends[b] = branch.second_decay.process(branch.second.read(branch.second_length.now - 1.0));
    }
    for (std::size_t b = 0; b < 2; ++b) {
        Branch& branch = branches_[b];
        const double wobble = wobble_share_ * wobble_frames_ * branch.wobble.next();
        const double spread = branch.wobbling.process(
            input + ends[1 - b], branch.wobbling_length.now + wobble, branch.wobbling_gain);
        const double delayed = branch.first.read(branch.first_length.now - 1.0);
        const double into_first = flushed(spread);
        branch.first.write(into_first);
        const double damped = branch.first_decay.process(delayed);
        const double into_second = flushed(
            branch.still.process(damped, branch.still_length.now, branch.still_gain));
        branch.second.write(into_second);
        loudest_ = std::max({loudest_, std::abs(into_first), std::abs(into_second)});
    }
    std::array<double, 2> outs{};
    for (std::size_t side = 0; side < 2; ++side) {
        double sum = 0.0;
        for (std::size_t k = 0; k < loop_taps[side].size(); ++k) {
            const Tap& tap = loop_taps[side][k];
            const Branch& branch = branches_[tap.branch];
            const BranchLengths& base = loop_branches[tap.branch];
            double value = 0.0;
            switch (tap.part) {
            case 0:
                value = branch.first.read(tap.age * branch.first_length.now / base.first);
                break;
            case 1:
                value = branch.still.tap(tap.age * branch.still_length.now / base.still);
                break;
            default:
                value = branch.second.read(tap.age * branch.second_length.now / base.second);
                break;
            }
            sum += tap.sign * tap_gains_[side][k] * value;
        }
        outs[side] = loop_output * sum;
    }
    out_left = outs[0];
    out_right = outs[1];
}

void LoopTank::settle(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    for (Branch& branch : branches_) {
        branch.wobble.settle(frames);
    }
}

double LoopTank::take_loudest() noexcept EVENFLOW_REALTIME
{
    const double loudest = loudest_;
    loudest_ = 0.0;
    return loudest;
}

void LoopTank::forget() noexcept EVENFLOW_REALTIME
{
    for (Allpass& diffuser : diffusers_) {
        diffuser.forget();
    }
    for (Branch& branch : branches_) {
        branch.wobbling.forget();
        branch.first.forget();
        branch.still.forget();
        branch.second.forget();
        branch.first_decay.forget();
        branch.second_decay.forget();
    }
    loudest_ = 0.0;
}

} // namespace evenflow::engine::reverb
