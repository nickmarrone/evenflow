// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_step_sequencer.hpp>

#include <evenflow/engine/cv_level.hpp>

#include "cv_settings.hpp"

#include <array>

namespace evenflow::engine {

namespace {

constexpr auto ports_in = detail::cv_ports<CvStepSequencer::inputs>(
    std::array<std::size_t, 3>{CvStepSequencer::synced, CvStepSequencer::length,
                               CvStepSequencer::direction},
    std::array<std::size_t, 1>{CvStepSequencer::reset});

constexpr std::size_t own_settings = CvStepSequencer::randomness + 1;
static_assert(own_settings + detail::first_own_setting == StepSequencerSetting::count);

} // namespace

CvStepSequencer::CvStepSequencer(const StepSequencer& sequencer, std::uint64_t seed, CvRange range)
    : settings_{.from = sequencer}, seed_(seed), range_(range)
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
    return {.inputs = ports_in, .outputs = {&range_, 1}};
}

void CvStepSequencer::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const StepSequencer& now = detail::settings_from(stretch, own_settings, settings_);
    const ModulationTime& time = stretch.time();
    place_.move(pace_ * static_cast<double>(stretch.elapsed()));
    if (now.synced) {
        place_ = CvCycle::in_song(now.length, time);
    } else if (stretch.in(reset).rose) {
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
    stretch.out(0, cv_levelled(value(now, here), by.from, shift.from, range_,
                            CvMakes::both_ways),
                cv_levelled(value(end, there), by.to, shift.to, range_,
                            CvMakes::both_ways));
}

void CvStepSequencer::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvStepSequencer&>(previous);
    place_ = was.place_;
    pace_ = was.pace_;
}

} // namespace evenflow::engine
