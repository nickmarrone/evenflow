// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The phaser (PHA-1, PHA-2): 2 to 12 all-pass stages in pairs, whose frequency an LFO and the
// input's envelope move, with a loop around them that has no delay of its own.

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/effects.hpp>

#include "effect_lfo.hpp"
#include "phaser_notches.hpp"
#include "remembered.hpp"
#include "swept_delay.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

class PhaserEffect final : public BuiltInEffect {
public:
    PhaserEffect(double sample_rate, std::uint64_t seed);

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
    // One side of a chain, of up to all its pairs.
    struct Chain {
        std::array<double, PhaserNotches::most_pairs> first{};
        std::array<double, PhaserNotches::most_pairs> second{};
        [[nodiscard]] double next(double in, const PhaserNotches::Pairs& at, std::size_t pairs,
                                  double feedback) noexcept EVENFLOW_REALTIME;
    };
    struct Chains {
        std::size_t pairs = 0;
        std::array<Chain, 2> sides{};
    };
    void rest() noexcept EVENFLOW_REALTIME;

    std::size_t fade_frames_;
    PhaserNotches notches_;
    Chains now_{};
    Chains former_{};
    std::size_t fade_left_ = 0; // of another number of stages (FX-2)
    std::array<Gliding, 2> octaves_;
    EffectLfo lfo_;
    Lingering lingering_;
    double attack_;
    double release_;
    double envelope_ = 0.0;
    Remembered above_lowest_{};
    bool started_ = false;
};

} // namespace evenflow::engine
