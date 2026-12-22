// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/lfo_player.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace evenflow::engine {

LfoPlayer::LfoPlayer(const Lfo& lfo, Tick ticks_per_bar, std::uint64_t seed) noexcept
    : lfo_(lfo), seed_(seed), ticks_per_bar_(ticks_per_bar), cycle_ticks_(static_cast<double>(lfo.cycle.ticks(ticks_per_bar))),
      offset_(std::fmod(lfo.phase_degrees / 360.0, 1.0))
{
}

void LfoPlayer::start_block(const ModulationTime& time, std::size_t ramp_frames) noexcept
    EVENFLOW_REALTIME
{
    time_ = time;
    ramp_frames_ = ramp_frames;
    if (time.ticks_per_bar != ticks_per_bar_) {
        ticks_per_bar_ = time.ticks_per_bar;
        cycle_ticks_ = static_cast<double>(lfo_.cycle.ticks(ticks_per_bar_));
    }
    set_steps();
    if (!held()) {
        if (lfo_.synced) {
            follow(time);
        } else if (time.starts) {
            // As if it had not run before (LFO-8).
            running_ = {};
        }
    }
    running_.leaving.set_target(0.0, ramp_frames);
}

void LfoPlayer::set_steps() noexcept EVENFLOW_REALTIME
{
    const double step = lfo_.synced ? time_.ticks_per_frame / cycle_ticks_
                                    : lfo_.rate_hz * time_.seconds_per_frame;
    // Synced, it stands still with the transport, though Smooth goes on.
    step_ = lfo_.synced && !time_.playing ? 0.0 : step;
    // From -1 to +1 in `smooth` halves of a cycle.
    furthest_ = lfo_.smooth > 0.0 ? 4.0 * step / lfo_.smooth
                                  : std::numeric_limits<double>::infinity();
}

void LfoPlayer::change(const Lfo& lfo) noexcept EVENFLOW_REALTIME
{
    if (lfo == lfo_) {
        return;
    }
    const bool same = lfo.same_waveform(lfo_);
    lfo_ = lfo;
    cycle_ticks_ = static_cast<double>(lfo.cycle.ticks(ticks_per_bar_));
    offset_ = std::fmod(lfo.phase_degrees / 360.0, 1.0);
    set_steps();
    if (!same && running_.started) {
        running_.left_at = running_.output;
        running_.leaving = {};
        running_.leaving.set_target(1.0, 0);
        running_.leaving.set_target(0.0, ramp_frames_);
    }
}

void LfoPlayer::follow(const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    // A little ahead, so that rounding never makes an edge a frame late: much less
    // than a frame, even in the longest cycle.
    constexpr double ahead = 1.0e-9;
    constexpr double same = 1.0e-6;
    const auto cycle_ticks = static_cast<Tick>(cycle_ticks_);
    const double phase = running_.phase;
    const std::int64_t cycle = running_.cycle;
    const Tick tick = time.counted(lfo_.cycle.bars > 0);
    running_.cycle = tick / cycle_ticks;
    running_.phase =
        (static_cast<double>(tick % cycle_ticks) + time.into_tick) / cycle_ticks_ + ahead;
    wrap();
    // Not where it was going: an edit put it there, or the transport moved. Where
    // playing starts there is nothing to click, and its first frame counts.
    const double moved =
        static_cast<double>(running_.cycle - cycle) + (running_.phase - phase);
    if (running_.started && !time.starts && std::abs(moved) > same) {
        leave();
    }
}

void LfoPlayer::wrap() noexcept EVENFLOW_REALTIME
{
    const double ended = std::floor(running_.phase);
    running_.phase -= ended;
    running_.cycle += static_cast<std::int64_t>(ended);
}

void LfoPlayer::leave() noexcept EVENFLOW_REALTIME
{
    running_.left_at = running_.output;
    running_.leaving = {};
    running_.leaving.set_target(1.0, 0);
}

double LfoPlayer::next() noexcept EVENFLOW_REALTIME
{
    Running& now = running_;
    // Held from the start, it stays at the start.
    if (!held()) {
        const double place = now.phase + offset_;
        const double ended = std::floor(place);
        const double output = lfo_output(
            lfo_, place - ended, static_cast<std::uint64_t>(now.cycle) + (ended > 0.0 ? 1U : 0U),
            seed_);
        now.smoothed = now.started
                           ? std::clamp(output, now.smoothed - furthest_, now.smoothed + furthest_)
                           : output;
        now.started = true;
        now.output = now.smoothed + now.leaving.next() * (now.left_at - now.smoothed);
        now.phase += step_;
        wrap();
    }
    return now.output;
}

void LfoPlayer::run(std::span<double> outputs) noexcept EVENFLOW_REALTIME
{
    Running& now = running_;
    const bool plain = !lfo_.hold && lfo_.waveform != LfoWaveform::random && lfo_.jitter == 0.0
                       && lfo_.smooth <= 0.0 && now.leaving.settled()
                       && now.leaving.value() == 0.0;
    if (!plain || outputs.empty()) {
        for (double& output : outputs) {
            output = next();
        }
        return;
    }
    for (double& output : outputs) {
        double place = now.phase + offset_;
        if (!(place >= 0.0 && place < 1.0)) {
            place -= std::floor(place);
        }
        output = place;
        now.phase += step_;
        if (!(now.phase >= 0.0 && now.phase < 1.0)) {
            wrap();
        }
    }
    lfo_outputs(lfo_, outputs);
    now.started = true;
    now.output = now.smoothed = outputs.back();
}

void LfoPlayer::retrigger() noexcept EVENFLOW_REALTIME
{
    if (!lfo_.synced && !held()) {
        running_.phase = 0.0;
        running_.cycle = 0;
    }
}

void LfoPlayer::take_over_from(const LfoPlayer& previous) noexcept EVENFLOW_REALTIME
{
    running_ = previous.running_;
    if (running_.started && !lfo_.same_waveform(previous.lfo_)) {
        leave();
    }
}

} // namespace evenflow::engine
