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
constexpr std::array<double, NetworkTank::lines> network_ms{{23.3, 25.7, 28.9, 31.3, 33.7, 36.7,
                                                             39.1, 41.9, 44.3, 47.3, 50.9, 53.9,
                                                             57.1, 60.7, 64.9, 69.1}};
// The allpasses' after them, at every Size.
constexpr std::array<double, NetworkTank::lines> network_allpass_ms{
    {7.9, 11.3, 6.1, 13.1, 9.7, 5.3, 12.1, 8.3, 10.7, 6.7, 13.9, 7.3, 9.1, 11.9, 5.9, 10.1}};
constexpr double network_allpass_gain = 0.6;
// Each length wobbles by two sines, whose rates have nothing in common, so that
// the wobble itself never settles into a rhythm.
constexpr double network_wobble_ms = 0.3;
constexpr std::array<double, 2> wobble_shares{{0.6, 0.4}};
// The angles the pairs swing by, in radians: far enough to keep partials from
// standing out, near enough that a held note stays in tune.
constexpr double turn_playing = 1.0;
constexpr double turn_frozen = 1.5;
constexpr double turn_hz = 0.5;
constexpr double golden = 0.6180339887498949; // spreads rates and phases evenly
// The input diffusers, in milliseconds, per side.
constexpr std::array<std::array<double, NetworkTank::diffusers>, 2> network_diffuser_ms{{
    {{4.7, 3.6, 12.7, 9.3}},
    {{5.3, 3.1, 11.9, 8.9}},
}};
constexpr std::array<double, NetworkTank::diffusers> diffuser_gains{{0.75, 0.75, 0.625, 0.625}};
// Rows of the Hadamard matrix of order 16: the left input goes into the lines by
// one, the right by another, and the two outputs come out by two more, so that
// even a mono input comes out as two different sides (RVB-5).
constexpr std::array<double, NetworkTank::lines> input_left{
    {1, -1, -1, 1, 1, -1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1}};
constexpr std::array<double, NetworkTank::lines> input_right{
    {1, -1, 1, -1, -1, 1, -1, 1, 1, -1, 1, -1, -1, 1, -1, 1}};
constexpr std::array<double, NetworkTank::lines> output_left{
    {1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1}};
constexpr std::array<double, NetworkTank::lines> output_right{
    {1, 1, -1, -1, 1, 1, -1, -1, -1, -1, 1, 1, -1, -1, 1, 1}};
constexpr double network_input = 0.5;
constexpr double network_output = 0.265;

// The Hadamard matrix of order 16, scaled to be orthogonal: lossless, and every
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
    constexpr double scale = 0.25; // 1 / sqrt(16)
    static_assert(NetworkTank::lines == 16);
    for (double& value : values) {
        value *= scale;
    }
}

} // namespace

void NetworkTank::Shelves::set(std::size_t line, const Shelf& shelf) noexcept EVENFLOW_REALTIME
{
    b0[line] = shelf.b0;
    b1[line] = shelf.b1;
    a1[line] = shelf.a1;
}

void NetworkTank::Shelves::process(PerLine& values) noexcept EVENFLOW_REALTIME
{
    for (std::size_t i = 0; i < lines; ++i) {
        const double output = b0[i] * values[i] + state[i];
        state[i] = b1[i] * values[i] - a1[i] * output;
        values[i] = output;
    }
}

void NetworkTank::allocate(double rate)
{
    rate_ = rate;
    glide_alpha_ = glide_alpha(rate);
    wobble_frames_ = network_wobble_ms * rate / 1000.0;
    // Rates from `low` to `high`, spread evenly and in no order.
    const auto spread = [](double low, double high, double place) {
        return low + (high - low) * std::fmod(place * golden, 1.0);
    };
    constexpr double turn = 2.0 * std::numbers::pi;
    for (std::size_t i = 0; i < lines; ++i) {
        const auto place = static_cast<double>(i);
        const double longest = network_ms[i] * longest_scale * rate / 1000.0 + wobble_frames_;
        lines_[i].allocate(static_cast<std::size_t>(std::ceil(longest)) + 2);
        const double allpass = std::max(1.0, std::round(network_allpass_ms[i] * rate / 1000.0));
        allpass_lengths_[i] = static_cast<std::size_t>(allpass);
        allpasses_[i].allocate(allpass_lengths_[i]);
        wobbles_[i][0].start(spread(0.35, 0.8, place), rate, turn * std::fmod(place * golden, 1.0));
        wobbles_[i][1].start(spread(0.13, 0.31, place + 0.5), rate,
                             turn * std::fmod((place + 0.5) * golden, 1.0));
    }
    for (std::size_t i = 0; i < pairs; ++i) {
        const auto place = static_cast<double>(i);
        turns_[i].start(spread(0.6, 1.4, place) * turn_hz, rate,
                        turn * std::fmod(place * golden, 1.0));
    }
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t i = 0; i < diffusers; ++i) {
            const double length = std::round(network_diffuser_ms[side][i] * rate / 1000.0);
            diffuser_lengths_[side][i] = {.now = length, .target = length};
            diffusers_[side][i].allocate(static_cast<std::size_t>(length) + 2);
        }
    }
    decay_known_ = false;
}

double NetworkTank::longest() const noexcept EVENFLOW_REALTIME
{
    double line = 0.0;
    for (std::size_t i = 0; i < lines; ++i) {
        line = std::max(line, std::max(lengths_[i].now, lengths_[i].target)
                                  + static_cast<double>(allpass_lengths_[i]));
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

void NetworkTank::set_decay(const Decay& decay) noexcept EVENFLOW_REALTIME
{
    // Working it out costs more than using it, and it seldom changes.
    const bool same = decay_known_ && decay == decay_;
    decay_ = decay;
    decay_known_ = true;
    const double low_k = corner_k(decay.low_corner, rate_);
    const double high_k = corner_k(decay.high_corner, rate_);
    for (std::size_t i = 0; i < lines; ++i) {
        if (same && decay_lengths_[i] == lengths_[i].now) {
            continue;
        }
        decay_lengths_[i] = lengths_[i].now;
        // An allpass's own delay loses what Decay says for its length, so that its
        // ringing dies away just as fast as the rest; the line loses what is left.
        const auto allpass = static_cast<double>(allpass_lengths_[i]);
        LineDecay whole;
        whole.set(decay, lengths_[i].now + allpass, rate_, low_k, high_k);
        allpass_loss_[i] = decay_gain(allpass * (1.0 - decay.frozen), decay.seconds, rate_);
        line_loss_[i] = whole.gain / allpass_loss_[i];
        low_.set(i, whole.low);
        high_.set(i, whole.high);
    }
    // The lines are heard after their loss: made up for as a whole, so that a short
    // Decay is no quieter for it.
    double energy = 0.0;
    for (const double loss : line_loss_) {
        energy += loss * loss;
    }
    output_gain_ = network_output * std::sqrt(static_cast<double>(lines) / energy);
}

void NetworkTank::move(std::size_t frames, bool at_once) noexcept EVENFLOW_REALTIME
{
    const double share = 1.0 / static_cast<double>(std::max<std::size_t>(frames, 1));
    const auto aim = [share, at_once](double& now, double& step, double target) noexcept
                         EVENFLOW_REALTIME {
                             if (at_once) {
                                 now = target;
                             }
                             step = share * (target - now);
                         };
    // Frozen, the lengths hold still: reading between two frames loses highs.
    const double wobble = (1.0 - decay_.frozen) * wobble_frames_;
    for (std::size_t i = 0; i < lines; ++i) {
        double offset = 0.0;
        for (std::size_t n = 0; n < 2; ++n) {
            wobbles_[i][n].pass(frames);
            offset += wobble_shares[n] * std::sin(wobbles_[i][n].phase);
        }
        aim(wobble_.now[i], wobble_.step[i], wobble * offset);
    }
    const double swing = turn_playing + decay_.frozen * (turn_frozen - turn_playing);
    for (std::size_t i = 0; i < pairs; ++i) {
        turns_[i].pass(frames);
        const double angle = swing * std::sin(turns_[i].phase);
        aim(cosine_.now[i], cosine_.step[i], std::cos(angle));
        aim(sine_.now[i], sine_.step[i], std::sin(angle));
    }
}

void NetworkTank::set(const TankSettings& settings, std::size_t frames, bool at_once) noexcept
    EVENFLOW_REALTIME
{
    for (std::size_t i = 0; i < lines; ++i) {
        lengths_[i].target = std::max(2.0, std::round(network_ms[i] * settings.scale * rate_ / 1000.0));
        if (at_once) {
            lengths_[i].now = lengths_[i].target;
        }
    }
    set_decay(settings.decay);
    move(frames, at_once);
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
    PerLine outs{};
    for (std::size_t i = 0; i < lines; ++i) {
        lengths_[i].glide(glide_alpha_);
        wobble_.now[i] += wobble_.step[i];
        outs[i] = lines_[i].read_smooth(lengths_[i].now - 1.0 + wobble_.now[i]);
    }
    PerLine back{};
    for (std::size_t i = 0; i < lines; ++i) {
        back[i] = line_loss_[i] * outs[i];
    }
    // Heard after its loss, so that the tail follows Decay from the first echo on,
    // and before its damping, which would dull that echo.
    double left_sum = 0.0;
    double right_sum = 0.0;
    for (std::size_t i = 0; i < lines; ++i) {
        left_sum += output_left[i] * back[i];
        right_sum += output_right[i] * back[i];
    }
    low_.process(back);
    high_.process(back);
    for (std::size_t i = 0; i < lines; ++i) {
        const double delayed = allpass_loss_[i] * allpasses_[i].at(allpass_lengths_[i] - 1);
        const double held = back[i] + network_allpass_gain * delayed;
        allpasses_[i].write(held);
        back[i] = delayed - network_allpass_gain * held;
    }
    for (std::size_t i = 0; i < pairs; ++i) {
        cosine_.now[i] += cosine_.step[i];
        sine_.now[i] += sine_.step[i];
        // Between two angles a straight line cuts the corner: back onto the circle.
        const double length = cosine_.now[i] * cosine_.now[i] + sine_.now[i] * sine_.now[i];
        const double onto = 1.5 - 0.5 * length;
        const double cosine = onto * cosine_.now[i];
        const double sine = onto * sine_.now[i];
        const double a = back[i];
        const double b = back[i + pairs];
        back[i] = cosine * a - sine * b;
        back[i + pairs] = sine * a + cosine * b;
    }
    hadamard(back);
    for (std::size_t i = 0; i < lines; ++i) {
        const double written = flushed(
            back[i] + network_input * (input_left[i] * input[0] + input_right[i] * input[1]));
        lines_[i].write(written);
        loudest_ = std::max(loudest_, std::abs(written));
    }
    out_left = output_gain_ * left_sum;
    out_right = output_gain_ * right_sum;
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
    for (Ring& allpass : allpasses_) {
        allpass.forget();
    }
    low_.state = {};
    high_.state = {};
    for (auto& side : diffusers_) {
        for (Allpass& diffuser : side) {
            diffuser.forget();
        }
    }
    loudest_ = 0.0;
}

} // namespace evenflow::engine::reverb
