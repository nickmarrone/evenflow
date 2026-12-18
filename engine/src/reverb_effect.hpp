// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The reverb (RVB-1..7, FX-4, FX-6): a low and a high cut on the input, a
// pre-delay, early reflections, and a tank where the tail goes round and decays,
// then Width and Mix. It rings out when switched off (FX-6) and stops costing CPU
// once its tail is under -120 dBFS (FX-5).
//
// Until a person has listened to both, it has two tanks (reverb_tanks.hpp), and
// its Candidate setting chooses which plays.

#include "reverb_tanks.hpp"

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/mixer.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

class ReverbEffect final : public BuiltInEffect {
public:
    explicit ReverbEffect(double sample_rate);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override;
    void reset() noexcept EVENFLOW_REALTIME override;

private:
    // A second-order state-variable filter in TPT form (Zavalishin, The Art of
    // VA Filter Design), stable while its cutoff moves.
    struct Filter {
        double ic1 = 0.0;
        double ic2 = 0.0;
    };

    struct Values {
        double pre_delay = 10.0;
        double size = 50.0;
        double decay = 2.0;
        double early = 1.0; // a gain
        double density = 80.0;
        double damping_low = 1.0;
        double damping_low_frequency = 200.0;
        double damping_high = 2.0;
        double damping_high_frequency = 5000.0;
        double low_cut = 20.0;
        double high_cut = 20000.0;
        double width = 100.0;
        double freeze = 0.0;
        double candidate = 0.0;
    };

    void load(Values& values, Settings settings, std::size_t frame) const noexcept
        EVENFLOW_REALTIME;
    // Aims everything at what `values` says, at once if `at_once`.
    void aim(const Values& values, bool at_once) noexcept EVENFLOW_REALTIME;
    // Starts or stops each tank as the Candidate share needs it.
    void run_tanks() noexcept EVENFLOW_REALTIME;
    void forget_sound() noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double cut(std::size_t side, double input, double low_mix,
                             double high_mix) noexcept EVENFLOW_REALTIME;

    double sample_rate_ = 48000.0;
    std::size_t control_fade_frames_ = 1;
    double glide_alpha_ = 0.0;  // lengths: 90 % of the way in 100 ms
    double smooth_alpha_ = 0.0; // gains: 90 % of the way in 10 ms

    // What came in, after the cuts, for the pre-delay and the early reflections.
    std::array<reverb::Ring, 2> input_{};
    std::array<Filter, 2> low_{};
    std::array<Filter, 2> high_{};
    double low_g_ = 0.0;
    double high_g_ = 0.0;
    GainRamp low_cut_mix_{};
    GainRamp high_cut_mix_{};

    reverb::Length pre_delay_{};
    double early_scale_ = 1.0;
    double early_scale_target_ = 1.0;
    double early_gain_ = 1.0;
    double early_gain_target_ = 1.0;
    double side_gain_ = 1.0;
    double side_gain_target_ = 1.0;
    reverb::TankSettings tank_{};
    GainRamp freeze_share_{};
    // 0 for the network, 1 for the loop.
    GainRamp candidate_share_{};
    reverb::NetworkTank network_{};
    reverb::LoopTank loop_{};
    bool network_on_ = false;
    bool loop_on_ = false;

    bool initialized_ = false;
    std::uint64_t now_ = 0;
    bool has_loud_ = false;
    std::uint64_t last_loud_ = 0;
};

} // namespace evenflow::engine
