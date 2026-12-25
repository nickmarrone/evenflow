// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_cycle.hpp>
#include <evenflow/engine/cv_kept_settings.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/cv_slopes.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

// The LFO as a CV module (LFO-1 to LFO-9). Its output is right on the points and wherever its
// waveform has a corner or an edge, which keep their frames. Its outputs are those of SlopeOutput.
class CvLfo final : public CvModule {
public:
    // Its inputs: the settings, and what starts its cycle again. Level and Bias come last, as
    // in every module that makes something.
    enum Input : std::size_t {
        waveform, rate, synced, cycle, phase, shape, steps, jitter, smooth, hold,
        reset, // a gate
        level, bias,
        inputs
    };

    // `seed` picks its random values. `fast`: it may go beyond Lfo::max_rate_hz, and is then
    // worked out on every frame.
    CvLfo(std::uint64_t seed, CvRange range, bool fast);

    // The settings as its inputs have them.
    [[nodiscard]] static std::vector<double> settings_of(const Lfo& lfo, double level = 1.0,
                                                         double bias = 0.0);

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t /*max_frames*/) override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    // Cycles in a frame, whether or not the song goes on.
    [[nodiscard]] double pace(const Lfo& lfo, const ModulationTime& time) const noexcept
        EVENFLOW_REALTIME;
    // The waveform there, from -1 to +1.
    [[nodiscard]] double wave(const Lfo& lfo, CvCycle place) const noexcept EVENFLOW_REALTIME;
    // How much of a cycle it is to the next corner or edge.
    [[nodiscard]] static double to_corner(const Lfo& lfo, CvCycle place) noexcept EVENFLOW_REALTIME;
    // Which turn of the waveform that is.
    [[nodiscard]] static std::int64_t turn(const Lfo& lfo, const CvCycle& place) noexcept
        EVENFLOW_REALTIME;
    void put(CvStretch& stretch, double from, double to) noexcept EVENFLOW_REALTIME;

    std::uint64_t seed_;
    std::array<CvRange, SlopeOutput::count> ranges_;
    CvKeptSettings<Lfo> settings_{};
    bool fast_;
    double sample_rate_ = 48000.0;

    bool started_ = false;
    bool held_ = false;
    CvCycle place_{};   // its Phase not counted in
    double pace_ = 0.0; // over the last stretch
    Lfo before_{};      // the settings of then, but for a held one
    std::int64_t turn_ = 0; // of its waveform, its Phase counted in
    CvPulse ended_{};       // a turn
    CvTrail trail_{};   // before Level and Bias, from -1 to +1
};

} // namespace evenflow::engine
