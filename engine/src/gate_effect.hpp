// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The gate (GAT-1 to GAT-3): open from the first frame that reaches the threshold until what it
// listens to has been below the lower one, by Hysteresis, for as long as Hold says. The gain goes
// 90 % of the way in the time of its attack or release, and then arrives.

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/mixer.hpp>

#include "look_ahead_delay.hpp"
#include "remembered.hpp"
#include "sidechain_key.hpp"

#include <cstddef>
#include <optional>
#include <span>

namespace evenflow::engine {

class GateEffect final : public BuiltInEffect {
public:
    GateEffect(double sample_rate, std::span<const double> settings);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override { return delay_.rings(); }
    void reset() noexcept EVENFLOW_REALTIME override;
    // Open as long as the sound is let through, whichever way it is turned.
    [[nodiscard]] GateTape* gate_tape() noexcept EVENFLOW_REALTIME override { return &tape_; }
    void hear_sidechain(double* left, double* right,
                        bool from_source) noexcept EVENFLOW_REALTIME override
    {
        key_.listen_to(left, right, from_source);
    }
    [[nodiscard]] std::size_t latency() const noexcept override { return delay_.latency(); }
    [[nodiscard]] std::size_t fills_in() const noexcept override
    {
        return 2 * latency();
    }
    [[nodiscard]] std::optional<EffectReading> reading() const noexcept EVENFLOW_REALTIME override
    {
        return reading_;
    }

private:
    // Whether it is open after `frames` frames at this level.
    void hear(Settings settings, std::size_t n, double level,
                std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Moves the gain to where it is after `frames` frames.
    void move_gain(Settings settings, std::size_t n, std::size_t frames) noexcept
        EVENFLOW_REALTIME;

    double sample_rate_;
    std::size_t fade_frames_;
    LookAheadDelay delay_;
    SidechainKey key_;
    bool open_ = false;
    double held_ = 0.0; // for how many frames it has been below, while it is open
    double gain_ = 0.0;
    bool started_ = false;
    GainRamp turned_over_{};
    Remembered opens_at_{};
    Remembered closes_at_{};
    Remembered attack_{};
    Remembered release_{};
    EffectReading reading_{};
    GateTape tape_{};
};

} // namespace evenflow::engine
