// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_step_sequencer.hpp>

#include <evenflow/engine/cv_level.hpp>

#include "cv_settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace evenflow::engine {

namespace {

constexpr auto ports_in = detail::cv_ports<CvStepSequencer::inputs>(
    std::array<std::size_t, 4>{CvStepSequencer::synced, CvStepSequencer::length,
                               CvStepSequencer::direction, CvStepSequencer::semitones},
    std::array<std::size_t, 1>{CvStepSequencer::reset});

constexpr std::size_t own_settings = CvStepSequencer::semitones + 1;
static_assert(own_settings + detail::first_own_setting == StepSequencerSetting::gate);

} // namespace

CvStepSequencer::CvStepSequencer(const StepSequencer& sequencer, std::uint64_t seed, CvRange range)
    : settings_{.from = sequencer}, seed_(seed), ranges_{range, cv_unipolar}
{
}

std::vector<double> CvStepSequencer::settings_of(const StepSequencer& sequencer, double level_at,
                                                 double bias_at)
{
    std::vector<double> all(inputs, 0.0);
    detail::put_settings(sequencer, own_settings, all);
    all[level] = level_at;
    all[bias] = 0.5 * (bias_at + 1.0);
    return all;
}

CvPorts CvStepSequencer::ports() const noexcept
{
    return {.inputs = ports_in, .outputs = ranges_};
}

void CvStepSequencer::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const StepSequencer& now = detail::settings_from(stretch, own_settings, settings_);
    const ModulationTime& time = stretch.time();
    place_.move(pace_ * static_cast<double>(stretch.elapsed()));
    if (now.synced) {
        place_ = CvCycle::in_song(now.length, time);
    }
    const bool restarts = !now.synced && stretch.in(reset).rose;
    if (restarts) {
        place_ = {};
    }
    // Synced, it stands still with the song.
    pace_ = !now.synced    ? now.rate_hz / sample_rate_
            : time.playing ? time.ticks_per_frame
                                 / static_cast<double>(now.length.ticks(time.ticks_per_bar))
                           : 0.0;

    const CvCycle here = place_.after(CvCycle::ahead);
    // To where it has glided to the step, or to the next step.
    const double corner = (here.phase < now.glide ? now.glide : 1.0) - here.phase;
    CvCycle::cut_at(stretch, corner, pace_);
    move_gate(stretch, now, here, restarts);
    const StepSequencer& end = detail::settings_to(stretch, own_settings, settings_);
    if (!now.synced) {
        pace_ = 0.5 * (now.rate_hz + end.rate_hz) / sample_rate_;
    }
    const CvCycle there = here.after(CvCycle::way(stretch, corner, pace_));
    const auto value = [&](const StepSequencer& sequencer, const CvCycle& at) noexcept
        EVENFLOW_REALTIME {
            return step_output(sequencer, static_cast<std::uint64_t>(at.cycle), at.phase, seed_);
        };
    const CvReading by = stretch.in(level);
    const CvReading shift = stretch.in(bias);
    stretch.out(0, cv_levelled(value(now, here), by.from, shift.from, ranges_[0],
                            CvMakes::both_ways),
                cv_levelled(value(end, there), by.to, shift.to, ranges_[0],
                            CvMakes::both_ways));
}

void CvStepSequencer::move_gate(CvStretch& stretch, const StepSequencer& now, const CvCycle& here,
                                bool restarts) noexcept EVENFLOW_REALTIME
{
    const bool stands = !(pace_ > 0.0); // with the song
    const bool begins = !stands
                        && (restarts || here.cycle != step_
                            || here.phase < into_ - CvCycle::ahead);
    into_ = here.phase;
    if (stands) {
        step_ = -1; // it begins it again when it goes on
        on_ = false;
    } else {
        step_ = here.cycle;
        const int step = step_played(now, static_cast<std::uint64_t>(here.cycle), seed_);
        const double own = now.gates[static_cast<std::size_t>(step)];
        const double long_for = own * now.gate_length;
        const double ends = long_for > 0.0 ? long_for : now.trigger_s * sample_rate_ * pace_;
        if (begins) {
            // Not where the song starts in the midst of a step.
            on_ = own > 0.0 && here.phase < pace_ + CvCycle::ahead;
            if (on_ && stretch.last(StepSequencer::gate_output) > 0.0) {
                stretch.cut(0);
                stretch.out(StepSequencer::gate_output, 0.0);
                return;
            }
        }
        on_ = on_ && here.phase < ends;
        const double left = std::ceil((ends - here.phase) / pace_ - 1.0e-6);
        if (on_ && left < static_cast<double>(stretch.length())) {
            stretch.cut(std::max<std::int64_t>(1, static_cast<std::int64_t>(left)));
        }
    }
    stretch.out(StepSequencer::gate_output, on_ ? cv_gate_volts : 0.0);
}

void CvStepSequencer::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvStepSequencer&>(previous);
    place_ = was.place_;
    pace_ = was.pace_;
    step_ = was.step_;
    into_ = was.into_;
    on_ = was.on_;
}

} // namespace evenflow::engine
