// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The chorus (CHO-1): up to four voices a side, each late by a delay that the LFO moves, at
// places spread evenly over its cycle. What is under Low Dry goes past them.

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/mixer.hpp>

#include "effect_lfo.hpp"
#include "remembered.hpp"
#include "swept_delay.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

class ChorusEffect final : public BuiltInEffect {
public:
    ChorusEffect(double sample_rate, std::uint64_t seed);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override
    {
        return lingering_.rings();
    }
    void reset() noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::size_t fills_in() const noexcept override;

private:
    static constexpr std::size_t most = ChorusSetting::most_voices;
    struct Side {
        SweptDelay line;
        std::array<Gliding, most> delays;
        double low = 0.0;  // of the cut
        double back = 0.0; // what goes in again
    };
    [[nodiscard]] static std::size_t voices_of(double value) noexcept EVENFLOW_REALTIME;
    void rest() noexcept EVENFLOW_REALTIME;

    double sample_rate_;
    std::size_t fade_frames_;
    BetweenSamples between_{};
    std::array<Side, 2> sides_;
    std::array<GainRamp, most> gains_{};
    EffectLfo lfo_;
    Lingering lingering_;
    Remembered cut_{};
    bool started_ = false;
};

} // namespace evenflow::engine
