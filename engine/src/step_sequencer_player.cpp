// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/step_sequencer_player.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

StepSequencerPlayer::StepSequencerPlayer(const StepSequencer& sequencer, Tick ticks_per_bar,
                                         std::uint64_t seed) noexcept
    : sequencer_(sequencer), seed_(seed), ticks_per_bar_(ticks_per_bar)
{
}

void StepSequencerPlayer::start_block(const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    time_ = time;
    ticks_per_bar_ = time.ticks_per_bar;
    set_step();
    if (sequencer_.synced) {
        follow(time);
    } else if (time.starts) {
        // From the start, as when the Project is played again (SEQ-6).
        running_ = {};
    }
}

void StepSequencerPlayer::set_step() noexcept EVENFLOW_REALTIME
{
    if (sequencer_.synced) {
        // It stands still with the transport.
        step_ = time_.playing ? time_.ticks_per_frame
                                    / static_cast<double>(sequencer_.length.ticks(ticks_per_bar_))
                              : 0.0;
    } else {
        step_ = sequencer_.rate_hz * time_.seconds_per_frame;
    }
}

void StepSequencerPlayer::follow(const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    // A little ahead, so that rounding never makes a step a frame late.
    constexpr double ahead = 1.0e-9;
    const Tick length = sequencer_.length.ticks(ticks_per_bar_);
    const Tick tick = std::max<Tick>(time.counted(sequencer_.length.bars > 0), 0);
    running_.played = tick / length;
    running_.into = (static_cast<double>(tick % length) + time.into_tick)
                        / static_cast<double>(length)
                    + ahead;
    const double ended = std::floor(running_.into);
    running_.into -= ended;
    running_.played += static_cast<std::int64_t>(ended);
}

double StepSequencerPlayer::next() noexcept EVENFLOW_REALTIME
{
    const double output = step_output(sequencer_,
                                      static_cast<std::uint64_t>(std::max<std::int64_t>(
                                          running_.played, 0)),
                                      running_.into, seed_);
    running_.into += step_;
    const double ended = std::floor(running_.into);
    running_.into -= ended;
    running_.played += static_cast<std::int64_t>(ended);
    return output;
}

void StepSequencerPlayer::run(std::span<double> outputs) noexcept EVENFLOW_REALTIME
{
    for (double& output : outputs) {
        output = next();
    }
}

void StepSequencerPlayer::change(const StepSequencer& sequencer) noexcept EVENFLOW_REALTIME
{
    sequencer_ = sequencer;
    set_step();
}

void StepSequencerPlayer::retrigger() noexcept EVENFLOW_REALTIME
{
    if (!sequencer_.synced) {
        running_ = {};
    }
}

} // namespace evenflow::engine
