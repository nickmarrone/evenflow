// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/groove.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// The values a Destination can have, and how its travel, from 0 to 1, runs
// through them.
struct DestinationRange {
    enum class Curve : std::uint8_t {
        linear,
        volume,      // a gain, along the fader's curve (MIX-8)
        logarithmic, // frequencies, times and Q, evenly in octaves
        cubic,       // times and depths from 0: fine at the bottom, the travel cubed
        centred_cubic, // depths either way: the same both ways from the middle
    };

    double min = 0.0;
    double max = 1.0;
    Curve curve = Curve::linear;
    // Whether a new Base Value is reached over the ramp rather than at once.
    bool smoothed = true;
    // How many values there are, evenly apart from `min` to `max`, for a switch or
    // a list (MOD-8); 0 where every value between them is one.
    std::size_t steps = 0;
    // A pitch in semitones, along a line, or a frequency, along a logarithmic curve: it can
    // be moved by octaves (TOOL-45).
    bool pitched = false;
    // An input of a CV module: an Offset is added to it in volts, at 100 % as they are
    // (TOOL-2), and may take it beyond the range, which is that of its own control.
    bool volts = false;

    // A volume, as a linear gain.
    [[nodiscard]] static constexpr DestinationRange volume() noexcept
    {
        return {.min = 0.0, .max = max_volume_gain, .curve = Curve::volume, .smoothed = true};
    }

    // A Send's level, as a linear gain (SEND-3).
    [[nodiscard]] static constexpr DestinationRange send_level() noexcept
    {
        return {.min = 0.0, .max = 1.0, .curve = Curve::volume, .smoothed = true};
    }

    // A pan, from -1 to +1.
    [[nodiscard]] static constexpr DestinationRange pan() noexcept
    {
        return {.min = MixerStrip::min_pan, .max = MixerStrip::max_pan};
    }

    // The crossfader, from -1 at A to +1 at B.
    [[nodiscard]] static constexpr DestinationRange crossfader() noexcept
    {
        return {.min = Crossfader::at_a, .max = Crossfader::at_b};
    }

    // How much of the grooves is heard.
    [[nodiscard]] static constexpr DestinationRange groove_amount() noexcept
    {
        return {.min = groove_least_amount, .max = groove_most_amount};
    }

    // A mute: 0, or 1 while muted. What follows it fades, so it need not.
    [[nodiscard]] static constexpr DestinationRange mute() noexcept
    {
        return stepped(0.0, 1.0, 2);
    }

    // A CV level, in volts. CV is not smoothed (CV-5).
    [[nodiscard]] static constexpr DestinationRange cv_level(double span_volts) noexcept
    {
        return {.min = -span_volts, .max = span_volts, .smoothed = false};
    }

    // What makes the notes of a MIDI Track (TOOL-51), in volts.
    [[nodiscard]] static constexpr DestinationRange notes_jack(NotesJack jack) noexcept
    {
        return {.min = jack == NotesJack::pitch ? -most_jack_volts : 0.0,
                .max = most_jack_volts,
                .smoothed = false,
                .volts = true};
    }
    static constexpr double most_jack_volts = 10.0;

    // What is added to a voice's pitch, in semitones (CV-17). It is CV too.
    [[nodiscard]] static constexpr DestinationRange voice_pitch() noexcept
    {
        return {.min = -VoicePitchDestination::max_semitones,
                .max = VoicePitchDestination::max_semitones,
                .smoothed = false,
                .pitched = true};
    }

    // A Stack's Layer Selector (STK-22): whole numbers.
    [[nodiscard]] static constexpr DestinationRange layer_selector() noexcept
    {
        return stepped(0.0, StackDevice::max_selector, StackDevice::max_selector + 1);
    }

    // A Macro's value (MAC-4), which moves without steps (MAC-5).
    [[nodiscard]] static constexpr DestinationRange macro() noexcept
    {
        return {.min = 0.0, .max = 1.0};
    }

    // An Amount's strength (MOD-7).
    [[nodiscard]] static constexpr DestinationRange strength() noexcept
    {
        return {.min = ModulationAmount::min_strength, .max = ModulationAmount::max_strength};
    }

    // A switch or a list of `count` values, 2 or more (MOD-8).
    [[nodiscard]] static constexpr DestinationRange stepped(double min, double max,
                                                            std::size_t count) noexcept
    {
        return {.min = min, .max = max, .smoothed = false, .steps = count};
    }

    // The same two for a value as the document has it, which for a volume is in
    // decibels rather than a gain. A linear value beyond the range has a travel
    // beyond [0, 1]. Not for the audio thread.
    [[nodiscard]] double travel_of_setting(double setting) const noexcept;
    [[nodiscard]] double setting_at(double travel) const noexcept;

    // The travel of a value, clamped to [0, 1], and the value at a travel in
    // [0, 1]: the nearest step, where there are steps.
    [[nodiscard]] double travel_of(double value) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double value_at(double travel) const noexcept EVENFLOW_REALTIME;

    // How much of the travel is an octave; 0 for what is not `pitched`.
    [[nodiscard]] double octave() const noexcept;

    friend bool operator==(const DestinationRange&, const DestinationRange&) = default;
};

} // namespace evenflow::engine
