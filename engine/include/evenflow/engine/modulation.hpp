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
// Source can name a Modulator wherever it lives (on a Track now, on the
// Project later).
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

// A Destination: what Modulation Amounts move. Main's volume, plugin parameters
// and Amounts join these later.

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
using ModulationDestination = std::variant<TrackVolumeDestination, CvLevelDestination>;

// How an Amount moves its Destination (ADR 0010). Range comes later.
enum class ModulationMode : std::uint8_t { offset };

// A Modulation Amount: one connection from a Source to a Destination.
struct ModulationAmount {
    // An Offset's strength runs from -100 % to +100 % of the Destination's
    // range (MOD-2).
    static constexpr double min_strength = -1.0;
    static constexpr double max_strength = 1.0;
    // A new mapping's strength (proposed).
    static constexpr double default_strength = 0.25;

    AmountId id{};
    // The Modulator that is its Source.
    ModulatorId source{};
    ModulationDestination destination;
    ModulationMode mode = ModulationMode::offset;
    // A fraction of the Destination's full range, applied to the Source's
    // output (MOD-2).
    double strength = default_strength;

    friend bool operator==(const ModulationAmount&, const ModulationAmount&) = default;
};

} // namespace evenflow::engine
