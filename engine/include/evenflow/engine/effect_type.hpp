// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What an effect that comes with Evenflow (FX-1) is to the rest: which there are, and the
// table of settings that each has. Which setting is where in an effect's table, and what
// its values mean, is in effects.hpp, for what works with that effect.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine {

struct DestinationRange;

enum class EffectKind : std::uint8_t {
    utility,
    eq,
    parametric_eq,
    delay,
    filter,
    compressor,
    limiter,
    gate,
    saturator,
    distortion,
    chorus,
    phaser,
    flanger,
    classic_filter,
    reverb,
    hardware_instrument,
    hardware_effect,
    note_length,
    arpeggiator,
    chord,
    scale,
    random,
    velocity
};

// One value of a list: how the document writes it, and how the panel shows it.
struct EffectSettingChoice {
    std::string_view word;
    std::string_view name;
};

// A setting of an effect. Its value is a number whatever its type: that is what
// modulation moves.
struct EffectSetting {
    enum class Type : std::uint8_t {
        number,   // from `min` to `max`
        decibels, // a level, from -infinity, which is silence, to `max`
        flag,     // a switch: 0 or 1
        list,     // the place in `choices`, from 0
    };

    enum class Curve : std::uint8_t {
        linear,
        logarithmic, // frequencies, times, ratios and Qs, even in ratio
        cubic,       // from 0 to max, the travel cubed
        centred_cubic, // the same both ways from 0 in the middle, to min and max
    };

    std::string_view key; // in the document
    std::string_view name;
    Type type = Type::number;
    double min = 0.0;
    double max = 1.0;
    double initial = 0.0;
    std::string_view unit{};
    int decimals = 0; // shown
    Curve curve = Curve::linear;
    // The first of a group that a card of many controls keeps in one row: this
    // setting and those after it, up to the next one that starts a group.
    bool starts_group = false;
    // While the effect is switched off it has its initial value, so that what it
    // holds on to rings out (FX-6).
    bool ends_when_off = false;
    std::span<const EffectSettingChoice> choices{};
    // Whether modulation moves it (FX-2). A Look Ahead or a Quality is
    // not a Destination, because a change of it recompiles the graph (FX-7).
    bool modulated = true;
    // An input of a CV module: what is mapped to it goes in as the volts it has (TOOL-2),
    // and may take it beyond `min` and `max`, which are those of its own control.
    bool volts = false;
    // Of those, one that only asks whether a gate is on (TOOL-33).
    bool gate = false;
    bool share = false; // shown in percent, 1 being 100 %

    // How its values are moved along and modulated, a level as a gain.
    [[nodiscard]] DestinationRange range() const noexcept;
    // What modulation has for a value of it: the gain of a level, else the value.
    [[nodiscard]] double base_of(double value) const noexcept;
    // Why this is not a value of it, or nothing where it is.
    [[nodiscard]] std::optional<std::string> refusal(double value) const;
    // The same for an end of a Range mapping (MOD-3), which may be between two
    // values of a switch or a list (MOD-8).
    [[nodiscard]] std::optional<std::string> range_end_refusal(double value) const;
};

struct EffectType {
    EffectKind kind;
    std::string_view key; // in the document
    std::string_view name;
    std::span<const EffectSetting> settings; // in the order of the panel
    // A delay or a reverb rings out when switched off (FX-6).
    bool rings_out = false;
    // Mix's default where the effect is not on a Return (FX-4).
    std::optional<double> mix_off_return{};
    // It listens to a second signal (SIDE-1): its device has a Sidechain, and its
    // settings a sidechain mix (SIDE-3).
    bool sidechain = false;
    // It is gear outside the computer (HWD-1): its device has HardwareCables.
    bool hardware = false;
    // It takes the Instrument position, and is no effect in a list of those.
    bool instrument = false;
    // A MIDI effect (MFX-1): it changes notes on their way to the Instrument, before which it
    // stands, and has no sound.
    bool notes = false;

    // Where the setting with this key is, if there is one.
    [[nodiscard]] std::optional<std::size_t> setting(std::string_view wanted) const noexcept;
    // The value each setting starts with; with `on_return` false, Mix starts at
    // `mix_off_return` where there is one.
    [[nodiscard]] std::vector<double> initial(bool on_return = true) const;
};

// Every effect, in the order they are listed, and one of them.
[[nodiscard]] std::span<const EffectType> effect_types() noexcept;
[[nodiscard]] const EffectType& effect_type(EffectKind kind) noexcept;

} // namespace evenflow::engine
