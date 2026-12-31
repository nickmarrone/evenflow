// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The effects that come with Evenflow (FX-1), and what settings each has.
//
// One table says it all, once: checking an effect's settings, saving them,
// modulating them (FX-2), showing them in its panel (FX-8) and running it all go
// by that table, so a setting or an effect added there has all of these. What an
// effect does to the sound is in built_in_effect.hpp.

#include <evenflow/engine/effect_type.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// The settings of a Hardware Instrument (HWD-1), and of the audio input of the pitch and gate
// device (HWD-2).
struct HardwareInstrumentSetting {
    static constexpr std::size_t gain = 0; // in decibels
    static constexpr std::size_t time = 1; // in milliseconds: what the gear itself takes
    static constexpr std::size_t count = 2;
};

// The settings of a Hardware Effect (HWD-4).
struct HardwareEffectSetting {
    static constexpr std::size_t send = 0; // in decibels, as is the next
    static constexpr std::size_t back = 1;
    static constexpr std::size_t mix = 2;  // in percent
    static constexpr std::size_t time = 3; // in milliseconds, as of an Instrument
    static constexpr std::size_t count = 4;
};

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

// The limiter's settings (LIM-1..3), in the order they work in. It has no Mix: what was mixed
// back in could be above the ceiling.
struct LimiterSetting {
    static constexpr std::size_t gain = 0;    // dB
    static constexpr std::size_t ceiling = 1; // dBFS
    static constexpr std::size_t release = 2; // ms
    static constexpr std::size_t release_auto = 3;
    static constexpr std::size_t between = 4; // whether it looks between the samples
    static constexpr std::size_t look_ahead = 5; // LimiterLookAhead
    static constexpr std::size_t link = 6;       // percent
    static constexpr std::size_t count = 7;
};
// What its Look Ahead can be (LIM-2), and how long each is in milliseconds.
struct LimiterLookAhead {
    static constexpr std::size_t one_ms = 0;
    static constexpr std::size_t three_ms = 1;
    static constexpr std::size_t five_ms = 2;
    static constexpr std::size_t count = 3;
    static constexpr std::array<double, count> milliseconds{{1.0, 3.0, 5.0}};
};

// The gate's settings (GAT-1..3, FX-4), in the order they work in.
struct GateSetting {
    static constexpr std::size_t threshold = 0;  // dBFS
    static constexpr std::size_t hysteresis = 1; // dB
    static constexpr std::size_t range = 2;      // dB: the level when it is shut
    static constexpr std::size_t attack = 3;     // ms
    static constexpr std::size_t hold = 4;       // ms
    static constexpr std::size_t release = 5;    // ms
    static constexpr std::size_t look_ahead = 6; // GateLookAhead
    static constexpr std::size_t turn_over = 7;
    static constexpr std::size_t mix = 8; // percent
    // What it listens to, as the compressor's.
    static constexpr std::size_t sidechain_mix = 9; // percent
    static constexpr std::size_t sidechain_low_cut = 10;
    static constexpr std::size_t sidechain_low_cut_frequency = 11; // Hz
    static constexpr std::size_t sidechain_high_cut = 12;
    static constexpr std::size_t sidechain_high_cut_frequency = 13; // Hz
    static constexpr std::size_t count = 14;
};
struct GateLookAhead {
    static constexpr std::size_t off = 0;
    static constexpr std::size_t one_ms = 1;
    static constexpr std::size_t five_ms = 2;
    static constexpr std::size_t count = 3;
    static constexpr std::array<double, count> milliseconds{{0.0, 1.0, 5.0}};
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
    static constexpr std::size_t count = 14;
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
