// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The effects that come with Evenflow (FX-1), and what settings each has.
//
// One table says it all, once: checking an effect's settings, saving them,
// modulating them (FX-2), showing them in its panel (FX-8) and running it all go
// by that table, so a setting or an effect added there has all of these. What an
// effect does to the sound is in built_in_effect.hpp.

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
    reverb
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
    // Whether modulation moves it (FX-2). Look Ahead is the one setting that is
    // not a Destination, because a change of it recompiles the graph (FX-7).
    bool modulated = true;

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

    // Where the setting with this key is, if there is one.
    [[nodiscard]] std::optional<std::size_t> setting(std::string_view wanted) const noexcept;
    // The value each setting starts with; with `on_return` false, Mix starts at
    // `mix_off_return` where there is one.
    [[nodiscard]] std::vector<double> initial(bool on_return = true) const;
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

// The parametric EQ's settings (PEQ-1..5): eight bands, each with six
// settings, then Output.
struct ParametricEqSetting {
    enum Field : std::size_t {
        on = 0,
        type = 1,
        frequency = 2,
        gain = 3,
        q = 4,
        sides = 5,
        fields = 6,
    };
    static constexpr std::size_t band_count = 8;
    static constexpr std::size_t output = band_count * fields;
    static constexpr std::size_t count = output + 1;
    [[nodiscard]] static constexpr std::size_t band(std::size_t n, Field field) noexcept
    {
        return n * fields + static_cast<std::size_t>(field);
    }
};

// What each band's Type can be (PEQ-2), as the setting's values are.
struct ParametricEqTypes {
    static constexpr std::size_t bell = 0;
    static constexpr std::size_t low_shelf = 1;
    static constexpr std::size_t high_shelf = 2;
    static constexpr std::size_t low_cut_12 = 3;
    static constexpr std::size_t low_cut_24 = 4;
    static constexpr std::size_t low_cut_48 = 5;
    static constexpr std::size_t high_cut_12 = 6;
    static constexpr std::size_t high_cut_24 = 7;
    static constexpr std::size_t high_cut_48 = 8;
    static constexpr std::size_t notch = 9;
    static constexpr std::size_t count = 10;
};

// What a band's Sides can be (PEQ-4), as the setting's values are.
struct ParametricEqSides {
    enum Value : std::size_t {
        both = 0,
        left = 1,
        right = 2,
        mid = 3,
        side = 4,
    };
    static constexpr std::size_t count = 5;
};

// The delay's settings (DLY-1..6), in the order of its panel.
struct DelaySetting {
    static constexpr std::size_t synced = 0;
    static constexpr std::size_t linked = 1;
    static constexpr std::size_t left_note = 2;
    static constexpr std::size_t right_note = 3;
    static constexpr std::size_t left_time = 4;
    static constexpr std::size_t right_time = 5;
    static constexpr std::size_t offset = 6;
    static constexpr std::size_t change = 7;
    static constexpr std::size_t ping_pong = 8;
    static constexpr std::size_t feedback = 9;
    static constexpr std::size_t low_cut = 10;
    static constexpr std::size_t low_cut_frequency = 11;
    static constexpr std::size_t high_cut = 12;
    static constexpr std::size_t high_cut_frequency = 13;
    static constexpr std::size_t freeze = 14;
    static constexpr std::size_t mix = 15;
    static constexpr std::size_t count = 16;
};
// What Change can be (DLY-2).
struct DelayChange {
    static constexpr std::size_t glide = 0;
    static constexpr std::size_t fade = 1;
    static constexpr std::size_t count = 2;
};
// The synced note lengths (DLY-1), shortest first: whole ticks and the words
// the document writes them as.
struct DelayNote {
    static constexpr std::size_t count = 21;
    static constexpr std::size_t sixteenth = 1;
    static constexpr std::size_t sixteenth_triplet = 0;
    static constexpr std::size_t eighth_triplet = 2;
    static constexpr std::size_t sixteenth_dotted = 3;
    static constexpr std::size_t eighth = 4;
    static constexpr std::size_t quarter_triplet = 5;
    static constexpr std::size_t eighth_dotted = 6;
    static constexpr std::size_t quarter = 7;
    static constexpr std::size_t half_triplet = 9;
    static constexpr std::size_t quarter_dotted = 10;
    static constexpr std::size_t half = 12;
    static constexpr std::size_t half_dotted = 16;
    static constexpr std::size_t whole = 20;
    static constexpr std::array<std::int64_t, count> ticks{{
        13440,  20160,  26880,  30240,  40320,  53760,  60480,
        80640,  100800, 107520, 120960, 141120, 161280, 181440,
        201600, 221760, 241920, 262080, 282240, 302400, 322560,
    }};
};

// The filter's settings (FLT-1..6, FX-4), which are in the order they work in.
struct FilterSetting {
    static constexpr std::size_t type = 0;
    static constexpr std::size_t slope = 1;
    static constexpr std::size_t frequency = 2;  // in Hz
    static constexpr std::size_t resonance = 3;  // in percent
    static constexpr std::size_t drive = 4;      // in decibels
    static constexpr std::size_t envelope = 5;   // in octaves
    static constexpr std::size_t attack = 6;     // in milliseconds
    static constexpr std::size_t release = 7;    // in milliseconds
    static constexpr std::size_t lfo = 8;        // in octaves
    static constexpr std::size_t lfo_waveform = 9;
    static constexpr std::size_t lfo_synced = 10;
    static constexpr std::size_t lfo_cycle = 11;
    static constexpr std::size_t lfo_rate = 12; // in Hz
    static constexpr std::size_t lfo_phase = 13; // in degrees
    static constexpr std::size_t mix = 14;       // in percent
    // How much of what the envelope follows is its sidechain's source (SIDE-3).
    static constexpr std::size_t sidechain_mix = 15; // in percent
    static constexpr std::size_t count = 16;
};
// What its Type can be (FLT-1), as the setting's values are.
struct FilterType {
    static constexpr std::size_t low_pass = 0;
    static constexpr std::size_t high_pass = 1;
    static constexpr std::size_t band_pass = 2;
    static constexpr std::size_t notch = 3;
    static constexpr std::size_t count = 4;
};
// What its Slope can be (FLT-1): 12 or 24 dB per octave.
struct FilterSlope {
    static constexpr std::size_t twelve = 0;
    static constexpr std::size_t twenty_four = 1;
    static constexpr std::size_t count = 2;
};

// The compressor's settings (CMP-1..5, CMP-7, FX-4), in the order they work in.
struct CompressorSetting {
    static constexpr std::size_t threshold = 0; // dBFS
    static constexpr std::size_t ratio = 1;     // :1
    static constexpr std::size_t limit = 2;     // Ratio inf:1
    static constexpr std::size_t knee = 3;      // dB
    static constexpr std::size_t attack = 4;    // ms
    static constexpr std::size_t release = 5;   // ms
    static constexpr std::size_t release_auto = 6;
    static constexpr std::size_t detect = 7; // DetectChoice
    static constexpr std::size_t makeup = 8; // dB
    static constexpr std::size_t makeup_auto = 9;
    static constexpr std::size_t look_ahead = 10; // LookAheadChoice
    static constexpr std::size_t mix = 11;        // percent
    // What it listens to (SIDE-3, CMP-6): how much is its sidechain's source, and the
    // cuts on it.
    static constexpr std::size_t sidechain_mix = 12; // percent
    static constexpr std::size_t sidechain_low_cut = 13;
    static constexpr std::size_t sidechain_low_cut_frequency = 14; // Hz
    static constexpr std::size_t sidechain_high_cut = 15;
    static constexpr std::size_t sidechain_high_cut_frequency = 16; // Hz
    static constexpr std::size_t count = 17;
};

// The reverb's settings (RVB-1..6, FX-4), in the order they work in.
struct ReverbSetting {
    static constexpr std::size_t pre_delay = 0;              // ms
    static constexpr std::size_t size = 1;                   // %
    static constexpr std::size_t decay = 2;                  // s, at 1 kHz
    static constexpr std::size_t early = 3;                  // dB
    static constexpr std::size_t density = 4;                // %
    static constexpr std::size_t damping_low = 5;            // times as fast as at 1 kHz
    static constexpr std::size_t damping_low_frequency = 6;  // Hz
    static constexpr std::size_t damping_high = 7;           // times as fast as at 1 kHz
    static constexpr std::size_t damping_high_frequency = 8; // Hz
    static constexpr std::size_t low_cut = 9;                // Hz; at its lowest, off
    static constexpr std::size_t high_cut = 10;              // Hz; at its highest, off
    static constexpr std::size_t width = 11;                 // %
    static constexpr std::size_t freeze = 12;
    static constexpr std::size_t mix = 13; // %
    // Which of the two reverbs plays, until a person has chosen one of them.
    static constexpr std::size_t candidate = 14;
    static constexpr std::size_t count = 15;
};
// The two reverbs that the Candidate setting chooses between.
struct ReverbCandidate {
    static constexpr std::size_t network = 0; // a feedback delay network
    static constexpr std::size_t loop = 1;    // two allpass branches in a loop
    static constexpr std::size_t count = 2;
};
// What its Detect can be (CMP-3), as the setting's values are.
struct DetectChoice {
    static constexpr std::size_t peak = 0;
    static constexpr std::size_t rms = 1;
    static constexpr std::size_t count = 2;
};
// What its Look Ahead can be (CMP-5), and how long each is in milliseconds.
struct LookAheadChoice {
    static constexpr std::size_t off = 0;
    static constexpr std::size_t one_ms = 1;
    static constexpr std::size_t five_ms = 2;
    static constexpr std::size_t ten_ms = 3;
    static constexpr std::size_t count = 4;
    static constexpr std::array<double, count> milliseconds{{0.0, 1.0, 5.0, 10.0}};
};

} // namespace evenflow::engine
