// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// An effect that comes with Evenflow, in a chain (chain.hpp, TRK-1, FX-1). It runs in
// the engine, between the plugins, which run in their Sandboxes.
//
// Switched off, it costs nothing: what goes in comes out (FX-6, TRK-3). Switching
// fades between the two. Nor does it cost anything on silence, once nothing is left
// of what went in before (FX-5).

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/delay_line.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/realtime.hpp>

#include "device_input.hpp"
#include "recent_sound.hpp"
#include "side_input.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace evenflow::engine {

// How a Hardware Device is joined to the device (HWD-1), if it is one: its input there, if
// the device has it, and how long what it sends takes to come back (HWD-7).
struct HardwareLink {
    std::optional<InputChannels> input{};
    std::size_t latency = 0; // in frames
    // Where a Hardware Effect sends (HWD-4), if the device has that.
    std::optional<InputChannels> output{};
};

// What a Hardware Effect sends in a block.
struct HardwareSend {
    InputChannels to{};
    std::vector<double> left{};
    std::vector<double> right{};
    bool sounds = false; // or it holds nothing
};

struct EffectNode {
    // UI thread. Its settings join `destinations`.
    EffectNode(const EffectDevice& device, double device_rate, DestinationValues& destinations,
               const HardwareLink& link = {});

    static constexpr std::size_t no_destination = static_cast<std::size_t>(-1);

    DeviceId id{};
    const EffectType* type = nullptr;
    bool enabled = true;
    double sample_rate = 0.0;
    // Its settings among the graph's DestinationValues (no_destination for one
    // that is not a Destination), and what each is set to, by the UI thread at
    // any time (RenderGraph::set_mixer()).
    std::vector<std::size_t> settings;
    std::vector<std::atomic<double>> bases;

    // What goes on across an edit (RT-2).
    struct Playing {
        std::unique_ptr<BuiltInEffect> effect;
        GainRamp on; // 1 while it is switched on, 0 while it is off
        bool broken = false; // what it put out last was not finite (SIG-5)
        bool untold = false; // that began, and take_broken() has not told of it
        std::size_t fills = 0; // the frames it still hears before it is faded in
        // On in the last block: those frames are counted. One that begins with its graph, and
        // is not put into a chain that plays, is heard at once.
        bool was_on = true;
    };
    Playing playing;
    // The input delayed by the effect's latency, for the dry side of a fade and for
    // the pass-through while it is switched off (FX-7, TRK-3). Its sound goes on
    // across an edit too, and fades to the new latency if that changed.
    DelayLine<2> bypass;

    // Scratch for the block: what its settings are, and what went in.
    std::vector<DestinationBlock> values;
    std::vector<double> dry_left;
    std::vector<double> dry_right;
    std::vector<double> open;

    // What it listens to (SIDE-1), filled before the chain plays: null for an effect
    // without a sidechain. Without a source it listens to its own input, and what an
    // edit took away still fades out there.
    std::unique_ptr<SideInput> side;
    bool has_source = false;
    std::optional<InputChannels> hardware_input;
    // Of a Hardware Effect that has both an output and an input there. Without them it is as if
    // it were off (HWD-11).
    std::unique_ptr<HardwareSend> send;
    // Of hardware: the loudest since the last read, for its card.
    struct PublishedGearLevels {
        std::atomic<double> out{0.0};
        std::atomic<double> in{0.0};
    };
    std::unique_ptr<PublishedGearLevels> gear;
    // It takes the Instrument position (HWD-1).
    [[nodiscard]] bool is_instrument() const noexcept EVENFLOW_REALTIME
    {
        return type->instrument;
    }
    // Whether reset() was called since the last call.
    [[nodiscard]] bool take_cleared() noexcept EVENFLOW_REALTIME
    {
        return std::exchange(cleared_, false);
    }

    // UI thread.
    void set(const EffectDevice& device) noexcept;
    void reserve_block(std::size_t frames);

    // Its latency in frames (FX-7), as the graph was made for it.
    [[nodiscard]] std::size_t latency() const noexcept EVENFLOW_REALTIME { return latency_; }
    // What its panel shows of what it did since the last call (CMP-7), if it has
    // something to show.
    [[nodiscard]] std::optional<EffectReading> take_reading() noexcept
    {
        return readings_ ? std::optional(readings_->read()) : std::nullopt;
    }
    // The levels of a Hardware Device (UI-151) since the last call.
    [[nodiscard]] GearLevels take_gear_levels() noexcept
    {
        return gear == nullptr
                   ? GearLevels{}
                   : GearLevels{.out = gear->out.exchange(0.0, std::memory_order_relaxed),
                                .in = gear->in.exchange(0.0, std::memory_order_relaxed)};
    }
    // The latest frames that went into it or came out of it, for its panel's
    // spectrum (PEQ-7), if it keeps them.
    [[nodiscard]] std::optional<EffectSound> sound(EffectSignal where,
                                                   std::span<float> into) const noexcept
    {
        const std::unique_ptr<RecentSound>& kept = where == EffectSignal::input ? input_ : output_;
        if (!kept) {
            return std::nullopt;
        }
        return EffectSound{.written = kept->read(into), .sample_rate = sample_rate};
    }

    // Audio thread.
    void set_bases(DestinationValues& destinations) const noexcept EVENFLOW_REALTIME;
    // Puts `frames` frames through it, in place; `listened`: what its sidechain
    // brings is heard in place of its output (SIDE-4).
    void process(const DestinationValues& destinations, const ModulationTime& time,
                 double* left, double* right, std::size_t frames, std::size_t fade_frames,
                 bool listened = false, const DeviceInputs& inputs = {}) noexcept
        EVENFLOW_REALTIME;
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
    // Of a gate (GAT-3): when it opened and shut in the last block. One that is switched off
    // is shut.
    [[nodiscard]] GateTape* gate_tape() noexcept EVENFLOW_REALTIME
    {
        GateTape* const tape = playing.effect->gate_tape();
        if (tape != nullptr && !is_on() && rests()) {
            tape->tell(0, false);
        }
        return tape;
    }
    // Has the effect forget all that it heard.
    void reset() noexcept EVENFLOW_REALTIME
    {
        cleared_ = true;
        playing.effect->reset();
        bypass.clear();
        if (side) {
            side->delay.clear();
        }
    }
    // Goes on from the same effect in the graph being replaced. Nothing is freed:
    // what this one began with is left there.
    void take_over_from(EffectNode& old) noexcept EVENFLOW_REALTIME;
    // An edit put it into a chain that plays: it fades in.
    void come_in() noexcept EVENFLOW_REALTIME
    {
        playing.on.set_target(0.0, 0);
        playing.was_on = false;
    }

private:
    void publish_reading() noexcept EVENFLOW_REALTIME
    {
        if (const std::optional<EffectReading> reading = playing.effect->reading();
            reading && readings_) {
            readings_->publish(reading->input_db, reading->reduction_db);
        }
    }
    [[nodiscard]] bool is_on() const noexcept EVENFLOW_REALTIME
    {
        return enabled && (type->instrument || !type->hardware || send != nullptr);
    }
    // Whether it is switched off, no longer fading, and (if it rings out) has
    // nothing left in it.
    [[nodiscard]] bool rests() const noexcept EVENFLOW_REALTIME
    {
        if (!(playing.on.settled() && playing.on.value() == 0.0)) {
            return false;
        }
        return type == nullptr || !type->rings_out || !playing.effect->rings();
    }
    // Before a block: fades it in or out as it is switched. One that remembers what it heard
    // begins anew, and first fills with the sound.
    void aim_switch(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Puts a block through the effect itself, with the settings read.
    void run(const ModulationTime& time, double* left, double* right,
             std::size_t frames) noexcept EVENFLOW_REALTIME;
    // The same for one that rings out when off (FX-6).
    void run_ringing(const ModulationTime& time, double* left, double* right,
                     std::size_t frames) noexcept EVENFLOW_REALTIME;
    // How long switching it on or off takes, where the chain's own fade is `fade_frames`.
    [[nodiscard]] std::size_t
    switching_frames(std::size_t fade_frames) const noexcept EVENFLOW_REALTIME;
    void read_settings(const DestinationValues& destinations) noexcept EVENFLOW_REALTIME;
    // Whether its sidechain brings a sound, or is heard: then it plays on silence too.
    [[nodiscard]] bool side_sounds(std::size_t frames) const noexcept EVENFLOW_REALTIME;
    // What its sidechain heard, heard in place of the output as far as it is listened to.
    void listen_to_side(double* left, double* right, std::size_t frames,
                        std::size_t fade_frames, bool listened) noexcept EVENFLOW_REALTIME;

    // Here rather than in the effect, which the audio thread takes to the next graph
    // while the UI thread reads them. None of an effect that shows no reading.
    std::unique_ptr<PublishedEffectReading> readings_;
    // The same for its sound, as it goes in and comes out: those of a parametric EQ
    // (PEQ-7).
    std::unique_ptr<RecentSound> input_;
    std::unique_ptr<RecentSound> output_;
    std::size_t latency_ = 0;
    std::size_t fills_in_ = 0; // BuiltInEffect::fills_in()
    bool cleared_ = false;
};

} // namespace evenflow::engine
