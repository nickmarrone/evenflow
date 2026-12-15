// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// An effect that comes with Evenflow, in a chain (chain.hpp, TRK-1, FX-1). It runs in
// the engine, between the plugins, which run in their Sandboxes.
//
// Switched off, it costs nothing: what goes in comes out (FX-6, TRK-3). Switching
// fades between the two. Nor does it cost anything on silence, once nothing is left
// of what went in before (FX-5).

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace evenflow::engine {

struct EffectNode {
    // UI thread. Its settings join `destinations`.
    EffectNode(const EffectDevice& device, double device_rate, DestinationValues& destinations);

    DeviceId id{};
    const EffectType* type = nullptr;
    bool enabled = true;
    double sample_rate = 0.0;
    // Its settings among the graph's DestinationValues, and what each is set to, by
    // the UI thread at any time (RenderGraph::set_mixer()).
    std::vector<DestinationValues::Index> settings;
    std::vector<std::atomic<double>> bases;

    // What goes on across an edit (RT-2).
    struct Playing {
        std::unique_ptr<BuiltInEffect> effect;
        GainRamp on; // 1 while it is switched on, 0 while it is off
        bool broken = false; // what it put out last was not finite (SIG-5)
        bool untold = false; // that began, and take_broken() has not told of it
    };
    Playing playing;

    // Scratch for the block: what its settings are, and what went in.
    std::vector<DestinationBlock> values;
    std::vector<double> dry_left;
    std::vector<double> dry_right;
    std::vector<double> open;

    // UI thread.
    void set(const EffectDevice& device) noexcept;
    void reserve_block(std::size_t frames);

    // Audio thread.
    void set_bases(DestinationValues& destinations) const noexcept EVENFLOW_REALTIME;
    // Puts `frames` frames through it, in place.
    void process(const DestinationValues& destinations, const ModulationTime& time,
                 double* left, double* right, std::size_t frames,
                 std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // The same over silence, while it does not ring.
    void skip(const DestinationValues& destinations, const ModulationTime& time,
              std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Whether silence that goes in may come out as a sound.
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME;
    // Whether it began to put out a signal that is not finite since the last call
    // (SIG-5). Such a block is silent, and the effect is reset.
    [[nodiscard]] bool take_broken() noexcept EVENFLOW_REALTIME
    {
        return std::exchange(playing.untold, false);
    }
    // Has the effect forget all that it heard.
    void reset() noexcept EVENFLOW_REALTIME { playing.effect->reset(); }
    // Goes on from the same effect in the graph being replaced. Nothing is freed:
    // what this one began with is left there.
    void take_over_from(EffectNode& old) noexcept EVENFLOW_REALTIME;
    // An edit put it into a chain that plays: it fades in.
    void come_in() noexcept EVENFLOW_REALTIME { playing.on.set_target(0.0, 0); }

private:
    // Whether it is switched off, no longer fading, and (if it rings out) has
    // nothing left in it.
    [[nodiscard]] bool rests() const noexcept EVENFLOW_REALTIME
    {
        if (!(playing.on.settled() && playing.on.value() == 0.0)) {
            return false;
        }
        return type == nullptr || !type->rings_out || !playing.effect->rings();
    }
    // Puts a block through the effect itself, with the settings read.
    void run(const ModulationTime& time, double* left, double* right,
             std::size_t frames) noexcept EVENFLOW_REALTIME;
    // The same for one that rings out when off (FX-6).
    void run_ringing(const ModulationTime& time, double* left, double* right,
                     std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    void read_settings(const DestinationValues& destinations) noexcept EVENFLOW_REALTIME;
};

} // namespace evenflow::engine
