// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Modulation in the document (ADR 0010): Modulators, and the Amounts that
// connect a Modulation Source to a Destination.

#include <cstdint>
#include <variant>

namespace evenflow::engine {

enum class TrackId : std::uint64_t;
enum class DeviceId : std::uint64_t;

// Stable identities, unique across the Project like every other id, so a
// Source can name a Modulator wherever it lives, on a Track or on the Project.
enum class ModulatorId : std::uint64_t {};
enum class AmountId : std::uint64_t {};

// The LFO's waveforms (LFO-2). Only sine so far.
enum class LfoWaveform : std::uint8_t { sine };

// An LFO (LFO-1): a bipolar Modulator, its output from -1 to +1, running
// freely at its rate from phase 0.
struct Lfo {
    // LFO-3: free from 0.01 Hz, up to 400 Hz with the x10 range.
    static constexpr double min_rate_hz = 0.01;
    static constexpr double max_rate_hz = 400.0;
    // Until synced rates exist (LFO-3), a new LFO runs at 1 Hz (proposed).
    static constexpr double default_rate_hz = 1.0;

    ModulatorId id{};
    LfoWaveform waveform = LfoWaveform::sine;
    double rate_hz = default_rate_hz;

    friend bool operator==(const Lfo&, const Lfo&) = default;
};

// A Destination: what Modulation Amounts move. Main's volume joins these later.

// A track's volume (MIX-6).
struct TrackVolumeDestination {
    TrackId track{};

    friend bool operator==(const TrackVolumeDestination&, const TrackVolumeDestination&) = default;
};
// The level of a CV level device (CV-20).
struct CvLevelDestination {
    DeviceId device{};

    friend bool operator==(const CvLevelDestination&, const CvLevelDestination&) = default;
};
// The strength of an Amount (MOD-7), from -1 to +1. Only an Offset has one: on a
// Range mapping it does nothing, until that is an Offset again.
struct AmountDestination {
    AmountId amount{};

    friend bool operator==(const AmountDestination&, const AmountDestination&) = default;
};
// A parameter of a plugin (PLG-20), by the id the plugin gives it. Its values are
// the plugin's plain ones. It does nothing while the plugin is missing, or where
// the plugin takes no modulation for it.
struct PluginParameterDestination {
    DeviceId device{};
    std::uint32_t parameter = 0;

    friend bool operator==(const PluginParameterDestination&,
                           const PluginParameterDestination&) = default;
};
using ModulationDestination = std::variant<TrackVolumeDestination, CvLevelDestination,
                                           AmountDestination, PluginParameterDestination>;

// How an Amount moves its Destination (ADR 0010): an Offset adds to the Base
// Value, and a Range mapping sets it (MOD-3), in place of the control.
enum class ModulationMode : std::uint8_t { offset, range };

// A Modulation Amount: one connection from a Source to a Destination.
struct ModulationAmount {
    // An Offset's strength runs from -100 % to +100 % of the Destination's
    // range (MOD-2).
    static constexpr double min_strength = -1.0;
    static constexpr double max_strength = 1.0;
    // A new mapping's strength (proposed).
    static constexpr double default_strength = 0.25;
    // The curve runs from -100 % to +100 % (MOD-4).
    static constexpr double min_curve = -1.0;
    static constexpr double max_curve = 1.0;

    AmountId id{};
    // The Modulator that is its Source.
    ModulatorId source{};
    ModulationDestination destination;
    ModulationMode mode = ModulationMode::offset;
    // An Offset's: a fraction of the Destination's full range, applied to the
    // Source's output (MOD-2). A Range mapping has the default one.
    double strength = default_strength;
    // A Range mapping's (MOD-3): where the Source's lowest and highest output put
    // the Destination, in its own units: a volume in dB, -infinity for silence, a
    // CV level in volts, an Amount's strength, or a plugin parameter's plain value.
    // The minimum may be above the maximum. An Offset has 0.
    double minimum = 0.0;
    double maximum = 0.0;
    // How the Source's output is bent on its way (MOD-4): 0 is straight.
    double curve = 0.0;
    // The output goes from 0 to 1 rather than from -1 to +1, so that an Offset
    // moves its Destination one way only (MOD-16). A Range mapping goes one way
    // in any case, and only keeps this.
    bool unipolar = false;

    friend bool operator==(const ModulationAmount&, const ModulationAmount&) = default;
};

// What kinds of Amount reach a Destination (MOD-6).
struct DestinationAmounts {
    bool offsets = false; // modulated
    bool range = false;   // driven, its own control set aside (MOD-5)

    [[nodiscard]] bool any() const noexcept { return offsets || range; }
};

} // namespace evenflow::engine
