// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// An effect that comes with Evenflow, in a track's chain in the render graph
// (TRK-1, FX-1), or in Main's.
//
// It runs in the engine, between the plugins, which run in their Sandboxes in
// rounds: it ends the run before it, and takes its turn before the next one is sent
// (`before_run`). Those before the first run and after the last go with the track's
// own sound, so in parallel with other tracks' (RT-3); one between two runs
// is the audio thread's.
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
#include <limits>
#include <memory>
#include <vector>

namespace evenflow::engine {

struct EffectNode {
    // After the last run of the chain.
    static constexpr std::uint32_t after_runs = std::numeric_limits<std::uint32_t>::max();

    // UI thread. Its settings join `destinations`.
    EffectNode(const EffectDevice& device, double device_rate, DestinationValues& destinations);

    DeviceId id{};
    const EffectType* type = nullptr;
    bool enabled = true;
    double sample_rate = 0.0;
    // How many of the chain's plugins come before it, and the run it comes before
    // (TrackNode::number_runs()).
    std::size_t plugins_before = 0;
    std::uint32_t before_run = after_runs;
    // Its settings among the graph's DestinationValues, and what each is set to, by
    // the UI thread at any time (RenderGraph::set_mixer()).
    std::vector<DestinationValues::Index> settings;
    std::vector<std::atomic<double>> bases;

    // What goes on across an edit (RT-2).
    struct Playing {
        std::unique_ptr<BuiltInEffect> effect;
        GainRamp on; // 1 while it is switched on, 0 while it is off
    };
    Playing playing;

    // Scratch for the block: what its settings are, and what went in.
    std::vector<DestinationBlock> values;
    std::vector<double> dry_left;
    std::vector<double> dry_right;

    // UI thread.
    void set(const EffectDevice& device) noexcept;
    void reserve_block(std::size_t frames);

    // Audio thread.
    void set_bases(DestinationValues& destinations) const noexcept EVENFLOW_REALTIME;
    // Puts `frames` frames through it, in place.
    void process(const DestinationValues& destinations, double* left, double* right,
                 std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // The same over silence, while it does not ring.
    void skip(const DestinationValues& destinations, std::size_t frames,
              std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Whether silence that goes in may come out as a sound.
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME;
    // Goes on from the same effect in the graph being replaced. Nothing is freed:
    // what this one began with is left there.
    void take_over_from(EffectNode& old) noexcept EVENFLOW_REALTIME;
    // An edit put it into a chain that plays: it fades in.
    void come_in() noexcept EVENFLOW_REALTIME { playing.on.set_target(0.0, 0); }

private:
    // Whether it is switched off, and no longer fading.
    [[nodiscard]] bool rests() const noexcept EVENFLOW_REALTIME
    {
        return playing.on.settled() && playing.on.value() == 0.0;
    }
    void read_settings(const DestinationValues& destinations) noexcept EVENFLOW_REALTIME;
};

} // namespace evenflow::engine
