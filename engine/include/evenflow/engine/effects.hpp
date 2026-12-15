// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The effects that come with Evenflow (FX-1), and what settings each has.
//
// One table says it all, once: checking an effect's settings, saving them,
// modulating them (FX-2), showing them in its panel (FX-8) and running it all go
// by that table, so a setting or an effect added there has all of these. What an
// effect does to the sound is in built_in_effect.hpp.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine {

struct DestinationRange;

enum class EffectKind : std::uint8_t { utility, eq };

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

    std::string_view key; // in the document
    std::string_view name;
    Type type = Type::number;
    double min = 0.0;
    double max = 1.0;
    double initial = 0.0;
    std::string_view unit{};
    int decimals = 0; // shown
    bool logarithmic = false; // moved evenly in octaves or decades
    std::span<const EffectSettingChoice> choices{};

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

    // Where the setting with this key is, if there is one.
    [[nodiscard]] std::optional<std::size_t> setting(std::string_view wanted) const noexcept;
    // The value each setting starts with.
    [[nodiscard]] std::vector<double> initial() const;
};

// Every effect, in the order they are listed, and one of them.
[[nodiscard]] std::span<const EffectType> effect_types() noexcept;
[[nodiscard]] const EffectType& effect_type(EffectKind kind) noexcept;

// The utility's settings (UTL-1..4), which are in the order they work in.
struct UtilitySetting {
    static constexpr std::size_t sides = 0;
    static constexpr std::size_t phase_left = 1;
    static constexpr std::size_t phase_right = 2;
    static constexpr std::size_t width = 3; // in percent
    static constexpr std::size_t gain = 4;  // in decibels
    static constexpr std::size_t count = 5;
};
// What its Sides can be (UTL-4), as the setting's values are.
struct UtilitySides {
    static constexpr std::size_t stereo = 0;
    static constexpr std::size_t left = 1;
    static constexpr std::size_t right = 2;
    static constexpr std::size_t swapped = 3;
    static constexpr std::size_t mono = 4;
    static constexpr std::size_t count = 5;
};

// The EQ's settings (EQ-1..3), in the order of its panel.
struct EqSetting {
    static constexpr std::size_t low = 0;        // in decibels
    static constexpr std::size_t mid = 1;        // in decibels
    static constexpr std::size_t high = 2;       // in decibels
    static constexpr std::size_t low_kill = 3;
    static constexpr std::size_t mid_kill = 4;
    static constexpr std::size_t high_kill = 5;
    static constexpr std::size_t low_split = 6;  // in Hz
    static constexpr std::size_t high_split = 7; // in Hz
    static constexpr std::size_t slope = 8;
    static constexpr std::size_t count = 9;
};
// What its Slope can be (EQ-3), as the setting's values are.
struct EqSlope {
    static constexpr std::size_t twenty_four = 0;
    static constexpr std::size_t forty_eight = 1;
    static constexpr std::size_t count = 2;
};

} // namespace evenflow::engine
