// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What an effect that comes with Evenflow does to the sound (FX-1). It runs in the
// engine itself, not in a Sandbox, in 64 bits; what settings it has is in
// effect_type.hpp. The render graph decides when it runs and switches it on and off
// (effect_node.hpp); an effect only turns the sound that goes in into what comes
// out.

#include <evenflow/engine/destination_block.hpp>
#include <evenflow/engine/effect_type.hpp>
#include <evenflow/engine/gate_tape.hpp>
#include <evenflow/engine/modulation_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>

namespace evenflow::engine {

// What an effect that has something to show publishes from the audio thread
// (CMP-7): the peak of the input and the largest gain reduction, both in dB, the
// reduction as a positive amount of attenuation.
struct EffectReading {
    double input_db = -std::numeric_limits<double>::infinity();
    double reduction_db = 0.0;
    friend bool operator==(const EffectReading&, const EffectReading&) = default;
};

// Where an effect's sound is read for its panel (PEQ-7): as it goes in, or as it
// comes out.
enum class EffectSignal : std::uint8_t { input, output };

// What was read of an effect's sound: how many frames it has had in all, which
// tells a reader whether new ones came since its last read, and at what rate.
struct EffectSound {
    std::uint64_t written = 0;
    double sample_rate = 0.0;
};

// Lock-free hand-over of an effect's readings, one audio thread and one UI thread.
class PublishedEffectReading {
public:
    PublishedEffectReading() = default;
    // Audio thread: raises each value to the new one if it is larger.
    void publish(double input_db, double reduction_db) noexcept EVENFLOW_REALTIME
    {
        raise(input_db_, input_db);
        raise(reduction_db_, reduction_db);
    }
    // Either thread: what was published since the last read; the peaks start again.
    [[nodiscard]] EffectReading read() noexcept EVENFLOW_REALTIME
    {
        return {.input_db = input_db_.exchange(-std::numeric_limits<double>::infinity(),
                                               std::memory_order_relaxed),
                .reduction_db = reduction_db_.exchange(0.0, std::memory_order_relaxed)};
    }

private:
    static void raise(std::atomic<double>& held, double value) noexcept EVENFLOW_REALTIME
    {
        if (value > held.load(std::memory_order_relaxed)) {
            held.store(value, std::memory_order_relaxed);
        }
    }

    std::atomic<double> input_db_{-std::numeric_limits<double>::infinity()};
    std::atomic<double> reduction_db_{0.0};
    static_assert(std::atomic<double>::is_always_lock_free);
};

struct DeviceInputs;
struct InputChannels;

// What a Hardware Device has to do with the device, over the next block (HWD-1, HWD-4).
struct HardwareSound {
    // What came in, and which of it is the gear's, if there is such an input.
    const DeviceInputs* inputs = nullptr;
    const std::optional<InputChannels>* from = nullptr;
    // Where an effect puts what goes to the gear, and what went into it as late as what comes
    // back: for as many frames as it is to process.
    double* send_left = nullptr;
    double* send_right = nullptr;
    const double* dry_left = nullptr;
    const double* dry_right = nullptr;
    // Where it tells how loud the gear's sound came in, before Gain or Return: the largest
    // sample.
    double* came_in = nullptr;
};

// The loudest that went to the gear and that came back from it, linear (UI-151).
struct GearLevels {
    double out = 0.0;
    double in = 0.0;
};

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
    // `time` is the tempo and transport over the same frames.
    using Settings = std::span<const DestinationBlock>;

    // Puts the next `frames` frames through it, in place.
    virtual void process(Settings settings, const ModulationTime& time, double* left,
                         double* right, std::size_t frames) noexcept EVENFLOW_REALTIME = 0;
    // The same over silence, while the effect does not ring: it costs next to
    // nothing (FX-5).
    virtual void skip(Settings settings, const ModulationTime& time,
                      std::size_t frames) noexcept EVENFLOW_REALTIME = 0;
    // Whether silence that goes in may come out as more than -120 dBFS, from what
    // went in before (FX-5).
    [[nodiscard]] virtual bool rings() const noexcept EVENFLOW_REALTIME = 0;
    // Audio thread, before process() or skip(): whether its device is switched on. One
    // that rings out when it is off (FX-6), and could go on without end, sees to it
    // that it dies away. The others ignore it.
    virtual void switched(bool /*on*/) noexcept EVENFLOW_REALTIME {}
    // Forgets all that went in before: it goes on as a new one would (SIG-5).
    virtual void reset() noexcept EVENFLOW_REALTIME = 0;
    // UI thread, before it plays: how many frames it delays its output (FX-7). One
    // whose settings change that is heard with the new delay once its settings have it,
    // which a new graph sees to.
    [[nodiscard]] virtual std::size_t latency() const noexcept { return 0; }
    // UI thread, before it plays: for how many frames it has to hear the sound before what it puts out has no
    // trace of where that began. So long it runs unheard when it is switched on (TRK-3).
    [[nodiscard]] virtual std::size_t fills_in() const noexcept { return 0; }
    // Audio thread: when it opened and shut, of one that is a gate (GAT-3); null for others.
    [[nodiscard]] virtual GateTape* gate_tape() noexcept EVENFLOW_REALTIME { return nullptr; }
    // What its panel shows of the last block (CMP-7); none, ever, from an effect that
    // shows no reading.
    [[nodiscard]] virtual std::optional<EffectReading> reading() const noexcept EVENFLOW_REALTIME
    {
        return std::nullopt;
    }
    // Audio thread, before process(): plays just the part of the sound that this
    // part of it works on (a band of the parametric EQ, PEQ-8), or, with none,
    // all of it again. Each change fades. An effect without parts ignores it.
    virtual void listen(std::optional<std::size_t> /*part*/) noexcept EVENFLOW_REALTIME {}
    // Audio thread, before the calls above for a block. Only hardware takes it.
    virtual void hear_hardware(const HardwareSound& /*sound*/) noexcept EVENFLOW_REALTIME {}
    // Audio thread, before process() or skip(): what its sidechain brings over the
    // next block (SIDE-1), in buffers of that many frames; `from_source` is false
    // when it listens to no source, which leaves it listening to its own input. One
    // that has a sidechain writes what it heard back into them, which Listen plays
    // (SIDE-4). Null buffers: it has no sidechain. One without one ignores it.
    virtual void hear_sidechain(double* /*left*/, double* /*right*/,
                                bool /*from_source*/) noexcept EVENFLOW_REALTIME
    {
    }
};

// UI thread; allocates. One for a device of this rate, seeded by the device's
// id so that its random LFO values are the device's own, with the document's
// settings where it needs them to set its latency (empty: the initial values).
[[nodiscard]] std::unique_ptr<BuiltInEffect>
make_built_in_effect(EffectKind kind, double sample_rate, std::uint64_t seed = 0,
                     std::span<const double> settings = {});

} // namespace evenflow::engine
