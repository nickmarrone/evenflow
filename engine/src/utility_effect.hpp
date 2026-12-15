// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The utility (UTL-1..4). All that it does is how much of each side goes to each
// side: what its Sides take, turned upside down or not by the phase switches, then
// the width, then the gain. With the settings it starts with it leaves the sound
// alone (FX-3).

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/mixer.hpp>

#include <array>
#include <cstddef>

namespace evenflow::engine {

class UtilityEffect final : public BuiltInEffect {
public:
    explicit UtilityEffect(double sample_rate);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override { return false; }
    void reset() noexcept EVENFLOW_REALTIME override;

private:
    // Goes where the switch and the list are at `frame`.
    void aim(Settings settings, std::size_t frame) noexcept EVENFLOW_REALTIME;

    // What each side takes of the sides that come in, with the phase.
    struct Taken {
        GainRamp of_left;
        GainRamp of_right;
    };
    Taken left_;
    Taken right_;
    std::size_t fade_frames_;
};

} // namespace evenflow::engine
