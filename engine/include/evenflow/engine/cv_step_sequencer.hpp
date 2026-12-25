// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_cycle.hpp>
#include <evenflow/engine/cv_kept_settings.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/step_sequencer.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

// The step sequencer as a CV module (SEQ-1 to SEQ-6). Each step begins on its frame.
class CvStepSequencer final : public CvModule {
public:
    enum Input : std::size_t {
        rate, synced, length, direction, glide, randomness,
        gate_length, trigger, semitones,
        reset, // a gate: one that runs freely starts from its first step again
        level, bias,
        inputs
    };

    // Its steps are `sequencer`'s, and its other settings inputs. `seed` picks its random
    // values.
    CvStepSequencer(const StepSequencer& sequencer, std::uint64_t seed, CvRange range);

    [[nodiscard]] static std::vector<double> settings_of(const StepSequencer& sequencer,
                                                         double level = 1.0, double bias = 0.0);

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t /*max_frames*/) override { sample_rate_ = sample_rate; }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    CvKeptSettings<StepSequencer> settings_;
    std::uint64_t seed_;
    // Whether its gate is on, and for how much of a step.
    void move_gate(CvStretch& stretch, const StepSequencer& now, const CvCycle& here,
                   bool restarts) noexcept EVENFLOW_REALTIME;

    std::array<CvRange, StepSequencer::outputs> ranges_;
    double sample_rate_ = 48000.0;

    CvCycle place_{};   // a cycle is a step
    double pace_ = 0.0; // over the last stretch

    std::int64_t step_ = -1; // the one whose gate it is
    double into_ = 0.0;      // how far it was in it
    bool on_ = false;
};

} // namespace evenflow::engine
