// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/follower_player.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {
namespace {

// RMS: the mean square's time constant (FOL-3).
constexpr double mean_seconds = 0.010;
// A Butterworth filter's damping: 2R = sqrt(2).
constexpr double damping = std::numbers::sqrt2;

// The share of the way to go each frame for 90 % of it in `seconds`.
double step_for(double seconds, double sample_rate) noexcept EVENFLOW_REALTIME
{
    const double frames = seconds * sample_rate;
    if (!(frames > 0.0)) {
        return 1.0;
    }
    return 1.0 - std::pow(0.1, 1.0 / frames);
}

} // namespace

FollowerPlayer::FollowerPlayer(const Follower& follower, double sample_rate) noexcept
    : follower_(follower), sample_rate_(sample_rate),
      mean_step_(1.0 - std::exp(-1.0 / (mean_seconds * sample_rate)))
{
    change(follower);
}

void FollowerPlayer::change(const Follower& follower) noexcept EVENFLOW_REALTIME
{
    follower_ = follower;
    gain_ = std::pow(10.0, follower.gain_db / 20.0);
    tune(low_cut_, follower.low_cut_hz);
    tune(high_cut_, follower.high_cut_hz);
    set_times();
}

void FollowerPlayer::set_times() noexcept EVENFLOW_REALTIME
{
    rise_step_ = step_for(follower_.rise_s, sample_rate_);
    fall_step_ = step_for(follower_.fall_s, sample_rate_);
}

void FollowerPlayer::tune(Cut& cut, double frequency) noexcept EVENFLOW_REALTIME
{
    if (frequency == cut.frequency) {
        return;
    }
    cut.frequency = frequency;
    // Kept below Nyquist, where the prewarping goes to infinity.
    const double highest = 0.49 * sample_rate_;
    cut.g = std::tan(std::numbers::pi * std::min(frequency, highest) / sample_rate_);
}

double FollowerPlayer::next(double left, double right) noexcept EVENFLOW_REALTIME
{
    std::array<double, 2> frame{left * gain_, right * gain_};
    // One frame through the state-variable filter: its high-pass and low-pass outputs.
    const auto filter = [](Cut& cut, std::size_t side, double in, bool high_pass) {
        const double g = cut.g;
        const double high = (in - (damping + g) * cut.s1[side] - cut.s2[side])
                            / (1.0 + damping * g + g * g);
        const double band = g * high + cut.s1[side];
        cut.s1[side] = g * high + band;
        const double low = g * band + cut.s2[side];
        cut.s2[side] = g * band + low;
        return high_pass ? high : low;
    };
    for (std::size_t side = 0; side < 2; ++side) {
        if (follower_.low_cut) {
            frame[side] = filter(low_cut_, side, frame[side], true);
        }
        if (follower_.high_cut) {
            frame[side] = filter(high_cut_, side, frame[side], false);
        }
    }
    double heard = 0.0;
    if (follower_.detect == FollowerDetect::peak) {
        heard = std::max(std::abs(frame[0]), std::abs(frame[1]));
    } else {
        for (std::size_t side = 0; side < 2; ++side) {
            mean_square_[side] += mean_step_ * (frame[side] * frame[side] - mean_square_[side]);
        }
        heard = std::sqrt(std::max(mean_square_[0], mean_square_[1]));
    }
    level_ += (heard > level_ ? rise_step_ : fall_step_) * (heard - level_);
    output_ = follower_scaled(follower_, level_);
    return output_;
}

void FollowerPlayer::skip(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < frames; ++n) {
        (void)next(0.0, 0.0);
    }
}

void FollowerPlayer::take_over_from(const FollowerPlayer& previous) noexcept EVENFLOW_REALTIME
{
    const Follower kept = follower_;
    const double sample_rate = sample_rate_;
    *this = previous;
    sample_rate_ = sample_rate;
    change(kept);
}

} // namespace evenflow::engine
