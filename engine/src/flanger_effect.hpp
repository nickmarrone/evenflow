// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The flanger (FLA-1, FLA-2): a short delay that the LFO moves, some of which goes in again.
// In Through Zero the dry sound is late too, and the other goes from before it to after it.

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/effects.hpp>

#include "effect_lfo.hpp"
#include "look_ahead_delay.hpp"
#include "swept_delay.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

class FlangerEffect final : public BuiltInEffect {
public:
    FlangerEffect(double sample_rate, std::uint64_t seed, std::span<const double> settings);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override
    {
        return lingering_.rings() || dry_.rings();
    }
    void reset() noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::size_t fills_in() const noexcept override;
    [[nodiscard]] std::size_t latency() const noexcept override { return dry_.latency(); }

private:
    struct Side {
        SweptDelay line;
        Gliding delay;
        double back = 0.0; // what goes in again
    };

    double sample_rate_;
    std::size_t fade_frames_;
    BetweenSamples between_{};
    std::array<Side, 2> sides_;
    LookAheadDelay dry_;
    EffectLfo lfo_;
    Lingering lingering_;
    bool started_ = false;
};

} // namespace evenflow::engine
