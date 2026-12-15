// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What an effect that comes with Evenflow does to the sound (FX-1). It runs in the
// engine itself, not in a Sandbox, in 64 bits; what settings it has is in
// effects.hpp. The render graph decides when it runs and switches it on and off
// (effect_node.hpp); an effect only turns the sound that goes in into what comes
// out.

#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/lfo_player.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace evenflow::engine {

class BuiltInEffect {
public:
    BuiltInEffect() = default;
    virtual ~BuiltInEffect() = default;
    BuiltInEffect(const BuiltInEffect&) = delete;
    BuiltInEffect& operator=(const BuiltInEffect&) = delete;

    // Audio thread; none allocates. `settings` has the value of each of its
    // settings, in the table's order, over the next `frames` frames: a level as a
    // gain (EffectSetting::base_of()). The first ones it is given it has at once;
    // from then on a switch or a list that changes is faded by the effect (FX-2).
    using Settings = std::span<const DestinationBlock>;

    // Puts the next `frames` frames through it, in place. `time` is the transport
    // and rate of the first frame, for an effect whose own LFO or time follows it.
    virtual void process(Settings settings, const ModulationTime& time, double* left,
                         double* right, std::size_t frames) noexcept EVENFLOW_REALTIME = 0;
    // The same over silence, while the effect does not ring: it costs next to
    // nothing (FX-5).
    virtual void skip(Settings settings, const ModulationTime& time,
                      std::size_t frames) noexcept EVENFLOW_REALTIME = 0;
    // Whether silence that goes in may come out as more than -120 dBFS, from what
    // went in before (FX-5).
    [[nodiscard]] virtual bool rings() const noexcept EVENFLOW_REALTIME = 0;
    // Forgets all that went in before: it goes on as a new one would (SIG-5).
    virtual void reset() noexcept EVENFLOW_REALTIME = 0;
};

// UI thread; allocates. One for a device of this rate, seeded by the device's
// id so that its random LFO values are the device's own.
[[nodiscard]] std::unique_ptr<BuiltInEffect> make_built_in_effect(EffectKind kind,
                                                                  double sample_rate,
                                                                  std::uint64_t seed = 0);

} // namespace evenflow::engine
