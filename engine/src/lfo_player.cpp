// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/lfo_player.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace evenflow::engine {

void LfoPlayer::start_block(double seconds_per_frame, std::size_t ramp_frames) noexcept
    EVENFLOW_REALTIME
{
    step_ = lfo_.rate_hz * seconds_per_frame;
    // From -1 to +1 in `smooth` halves of a cycle.
    furthest_ = lfo_.smooth > 0.0 ? 4.0 * step_ / lfo_.smooth
                                  : std::numeric_limits<double>::infinity();
    leaving_.set_target(0.0, ramp_frames);
    level_.set_target(lfo_.level, ramp_frames);
    bias_.set_target(lfo_.bias, ramp_frames);
}

double LfoPlayer::next() noexcept EVENFLOW_REALTIME
{
    // Held from the start, it stays at the start.
    if (!lfo_.hold || !started_) {
        const double output = lfo_output(lfo_, phase_, cycle_);
        smoothed_ = started_ ? std::clamp(output, smoothed_ - furthest_, smoothed_ + furthest_)
                             : output;
        started_ = true;
        place_ = smoothed_ + leaving_.next() * (left_at_ - smoothed_);
        phase_ += step_;
        const double ended = std::floor(phase_);
        phase_ -= ended;
        cycle_ += static_cast<std::uint64_t>(ended);
    }
    return std::clamp(place_ * level_.next() + bias_.next(), -1.0, 1.0);
}

void LfoPlayer::take_over_from(const LfoPlayer& previous) noexcept EVENFLOW_REALTIME
{
    const Lfo lfo = lfo_;
    *this = previous;
    lfo_ = lfo;
    if (started_ && !lfo.same_waveform(previous.lfo_)) {
        left_at_ = place_;
        leaving_ = {};
        leaving_.set_target(1.0, 0);
    }
}

} // namespace evenflow::engine
