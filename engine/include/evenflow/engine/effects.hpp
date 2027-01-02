// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The effects that come with Evenflow (FX-1), and what settings each has.
//
// One table says it all, once: checking an effect's settings, saving them,
// modulating them (FX-2), showing them in its panel (FX-8) and running it all go
// by that table, so a setting or an effect added there has all of these. What an
// effect does to the sound is in built_in_effect.hpp.

#include <evenflow/engine/effect_type.hpp>
#include <evenflow/engine/scales.hpp>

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

// How the saturator and the distortion are worked out (FX-9), as Quality's values are: four
// times the rate without a delay, or two, four or eight times with one.
struct EffectQuality {
    static constexpr std::size_t live = 0;
    static constexpr std::size_t twice = 1;
    static constexpr std::size_t four_times = 2;
    static constexpr std::size_t eight_times = 3;
    static constexpr std::size_t count = 4;
    static constexpr std::array<std::size_t, count> doublings{{2, 1, 2, 3}};
};
// Their curves (SAT-1).
struct ShapeCurve {
    static constexpr std::size_t soft = 0;
    static constexpr std::size_t tape = 1;
    static constexpr std::size_t tube = 2;
    static constexpr std::size_t hard = 3;
    static constexpr std::size_t fold = 4;
    static constexpr std::size_t sine = 5;
    static constexpr std::size_t count = 6;
};

// The saturator's settings (SAT-1..2, FX-4, FX-9), in the order they work in.
struct SaturatorSetting {
    static constexpr std::size_t drive = 0;  // dB
    static constexpr std::size_t colour = 1; // percent: below 0 the lows are driven harder
    static constexpr std::size_t bias = 2;   // percent
    static constexpr std::size_t curve = 3;  // ShapeCurve
    static constexpr std::size_t same_loudness = 4;
    static constexpr std::size_t output = 5;  // dB
    static constexpr std::size_t quality = 6; // EffectQuality
    static constexpr std::size_t mix = 7;     // percent
    static constexpr std::size_t count = 8;
};

// The Classic Filter's settings (CLF-1..16), in the order they work in. A character has only some
// of them.
struct ClassicFilterSetting {
    static constexpr std::size_t character = 0; // ClassicFilterCharacter
    static constexpr std::size_t type = 1;      // FilterPass
    static constexpr std::size_t raw_type = 2;  // the same, for Raw, which has no high pass
    static constexpr std::size_t low_cut = 3;   // Hz
    static constexpr std::size_t low_cut_resonance = 4; // percent
    static constexpr std::size_t frequency = 5; // Hz
    static constexpr std::size_t resonance = 6; // percent
    static constexpr std::size_t peak = 7;      // DiodePeak
    static constexpr std::size_t shape = 8;     // percent: low pass, notch in the middle, high pass
    static constexpr std::size_t band_pass = 9;
    static constexpr std::size_t open = 10;  // percent
    static constexpr std::size_t decay = 11; // ms
    static constexpr std::size_t mode = 12;  // GateMode
    static constexpr std::size_t drive = 13; // dB
    static constexpr std::size_t bass_compensation = 14; // percent
    static constexpr std::size_t quality = 15; // EffectQuality
    static constexpr std::size_t mix = 16;     // percent
    static constexpr std::size_t count = 17;
};
struct ClassicFilterCharacter {
    static constexpr std::size_t ladder = 0;
    static constexpr std::size_t twin = 1;
    static constexpr std::size_t sweep = 2;
    static constexpr std::size_t smooth_ladder = 3;
    static constexpr std::size_t four_stage = 4;
    static constexpr std::size_t low_pass_gate = 5;
    static constexpr std::size_t diode_ladder = 6;
    static constexpr std::size_t howl = 7;
    static constexpr std::size_t raw = 8;
    static constexpr std::size_t grit = 9;
    static constexpr std::size_t count = 10;
};
// Where the resonance of Diode Ladder lies: at the frequency, or below it as in the original.
struct DiodePeak {
    static constexpr std::size_t at_frequency = 0;
    static constexpr std::size_t original = 1;
    static constexpr std::size_t count = 2;
};
// What Howl, Raw and Grit let through.
struct FilterPass {
    static constexpr std::size_t low = 0;
    static constexpr std::size_t band = 1;
    static constexpr std::size_t high = 2;
    static constexpr std::size_t count = 3;
};
// What the Low Pass Gate moves (CLF-16).
struct GateMode {
    static constexpr std::size_t both = 0;
    static constexpr std::size_t low_pass = 1;
    static constexpr std::size_t level = 2;
    static constexpr std::size_t count = 3;
};
// Whether a character has the setting, which is then shown and can be mapped (CLF-1).
[[nodiscard]] bool classic_filter_has(std::size_t character, std::size_t setting) noexcept;

// The distortion's settings (DST-1..3, FX-4, FX-9), in the order they work in.
struct DistortionSetting {
    static constexpr std::size_t drive = 0;   // dB, half of it for each stage
    static constexpr std::size_t low_cut = 1; // Hz
    static constexpr std::size_t first_gain = 2; // dB, as is the second
    static constexpr std::size_t first_curve = 3; // ShapeCurve
    static constexpr std::size_t tightness = 4;   // percent
    static constexpr std::size_t second_gain = 5;
    static constexpr std::size_t second_curve = 6;
    static constexpr std::size_t low = 7; // dB, as are the next two
    static constexpr std::size_t middle = 8;
    static constexpr std::size_t high = 9;
    static constexpr std::size_t crush = 10; // whether it does
    static constexpr std::size_t bits = 11;
    static constexpr std::size_t rate = 12;    // Hz
    static constexpr std::size_t speaker = 13; // DistortionSpeaker
    static constexpr std::size_t output = 14;  // dB
    static constexpr std::size_t quality = 15; // EffectQuality
    static constexpr std::size_t mix = 16;     // percent
    static constexpr std::size_t count = 17;
};
struct DistortionSpeaker {
    static constexpr std::size_t off = 0;
    static constexpr std::size_t small_box = 1;
    static constexpr std::size_t open_back = 2;
    static constexpr std::size_t tall_stack = 3;
    static constexpr std::size_t count = 4;
};

// The settings of Note Length (LEN-1).
struct NoteLengthSetting {
    static constexpr std::size_t unit = 0;         // what gives the length: one of these
    static constexpr std::size_t by_note = 0;
    static constexpr std::size_t by_time = 1;
    static constexpr std::size_t by_share = 2;
    static constexpr std::size_t note = 1;         // the place in the list, from 1/64
    static constexpr std::size_t milliseconds = 2;
    static constexpr std::size_t share = 3;        // percent of its own
    static constexpr std::size_t at_release = 4;
    static constexpr std::size_t count = 5;
    // Which of lfo_cycle_words the first of the list is, and how many there are.
    static constexpr std::size_t first_note = 1;
    static constexpr std::size_t notes = 20;
};

// The settings of the Arpeggiator (ARP-1 to ARP-4).
struct ArpeggiatorSetting {
    static constexpr std::size_t order = 0; // one of these
    static constexpr std::size_t up = 0;
    static constexpr std::size_t down = 1;
    static constexpr std::size_t up_and_down = 2;
    static constexpr std::size_t down_and_up = 3;
    static constexpr std::size_t as_played = 4;
    static constexpr std::size_t together = 5;
    static constexpr std::size_t random = 6;
    static constexpr std::size_t walk = 7;
    static constexpr std::size_t octaves = 1;
    static constexpr std::size_t unit = 2; // what gives the rate: one of these
    static constexpr std::size_t by_note = 0;
    static constexpr std::size_t by_time = 1;
    static constexpr std::size_t note = 3; // the place in the list, which lfo_cycle_words begin with
    static constexpr std::size_t notes = 19;
    static constexpr std::size_t milliseconds = 4;
    static constexpr std::size_t gate = 5;  // percent of a step
    static constexpr std::size_t swing = 6; // percent of two steps that the first has
    static constexpr std::size_t repeats = 7;
    static constexpr std::size_t hold = 8;
    static constexpr std::size_t start_again = 9; // one of these
    static constexpr std::size_t with_first_key = 0;
    static constexpr std::size_t with_every_key = 1;
    static constexpr std::size_t with_bar = 2;
    static constexpr std::size_t pattern = 10; // whether there is one
    static constexpr std::size_t steps = 11;   // of the pattern
    // From here on the pattern's, these for each of its steps.
    static constexpr std::size_t first_step = 12;
    static constexpr std::size_t step_on = 0;
    static constexpr std::size_t step_velocity = 1; // percent of the key's
    static constexpr std::size_t step_octave = 2;
    static constexpr std::size_t step_tie = 3; // the note before goes on through it
    static constexpr std::size_t step_values = 4;
    static constexpr std::size_t most_steps = 32;
    static constexpr std::size_t count = first_step + most_steps * step_values;

    [[nodiscard]] static constexpr std::size_t of_step(std::size_t step, std::size_t value) noexcept
    {
        return first_step + step * step_values + value;
    }
};

// The settings by which Chord, Scale and Random have a Scale, from the one that each calls
// `scale` on.
struct EffectScaleSetting {
    static constexpr std::size_t root = 0;
    static constexpr std::size_t name = 1; // the place in named_scales(), or `own` behind them
    static constexpr std::size_t own = 2;  // from here on, whether it has each pitch above the root
    static constexpr std::size_t count = own + Scale::pitches;
};
// The Scale that they are; one chosen without a pitch has all.
[[nodiscard]] Scale scale_of(std::span<const double> settings) noexcept;

// The settings of Chord (CHD-1).
struct ChordSetting {
    static constexpr std::size_t in_scale = 0;
    static constexpr std::size_t strum = 1; // ms from the first note to the last
    static constexpr std::size_t direction = 2; // of that: 0 upward, 1 downward
    // From here on these for each added note.
    static constexpr std::size_t first_note = 3;
    static constexpr std::size_t note_on = 0;
    static constexpr std::size_t note_interval = 1; // semitones, or steps of the scale
    static constexpr std::size_t note_velocity = 2; // percent of the key's
    static constexpr std::size_t note_values = 3;
    static constexpr std::size_t most_notes = 6;
    static constexpr std::size_t scale = first_note + most_notes * note_values;
    static constexpr std::size_t count = scale + EffectScaleSetting::count;

    [[nodiscard]] static constexpr std::size_t of_note(std::size_t note, std::size_t value) noexcept
    {
        return first_note + note * note_values + value;
    }
};

// The settings of Scale (SCA-1).
struct ScaleSetting {
    static constexpr std::size_t others = 0; // those beside it: 0 moved to it, 1 left out
    static constexpr std::size_t transpose = 1;
    static constexpr std::size_t transpose_first = 2; // before the scale, else after
    static constexpr std::size_t scale = 3;
    static constexpr std::size_t count = scale + EffectScaleSetting::count;
};

// The settings of Random (NRN-1).
struct NoteRandomSetting {
    static constexpr std::size_t pitch = 0; // the most, in semitones or steps of the scale
    static constexpr std::size_t pitch_chance = 1; // percent
    static constexpr std::size_t pitch_direction = 2; // one of these
    static constexpr std::size_t upward = 0;
    static constexpr std::size_t downward = 1;
    static constexpr std::size_t both = 2;
    static constexpr std::size_t in_scale = 3;
    static constexpr std::size_t velocity = 4; // the most
    static constexpr std::size_t velocity_direction = 5;
    static constexpr std::size_t drop = 6; // percent
    static constexpr std::size_t scale = 7;
    static constexpr std::size_t count = scale + EffectScaleSetting::count;
};

// The settings of Velocity (NRN-2).
struct VelocitySetting {
    static constexpr std::size_t mode = 0; // 0 the curve, 1 always `value`
    static constexpr std::size_t low = 1;
    static constexpr std::size_t high = 2;
    static constexpr std::size_t curve = 3; // percent: above 0 soft ones become harder
    static constexpr std::size_t value = 4;
    static constexpr std::size_t count = 5;
};

// The chorus's settings (CHO-1, FX-4, FX-10).
struct ChorusSetting {
    static constexpr std::size_t voices = 0; // a side: 0 is one of them
    static constexpr std::size_t delay = 1;  // ms, as is the depth
    static constexpr std::size_t depth = 2;
    static constexpr std::size_t feedback = 3; // percent
    static constexpr std::size_t width = 4;    // percent
    static constexpr std::size_t low_dry = 5;  // Hz: under it the sound stays as it is
    static constexpr std::size_t lfo_waveform = 6; // as the filter's, in this order
    static constexpr std::size_t lfo_synced = 7;
    static constexpr std::size_t lfo_cycle = 8;
    static constexpr std::size_t lfo_rate = 9;
    static constexpr std::size_t lfo_phase = 10; // in degrees, of the right side
    static constexpr std::size_t mix = 11;       // percent
    static constexpr std::size_t count = 12;
    static constexpr std::size_t most_voices = 4;
};

// The phaser's settings (PHA-1..2, FX-4, FX-10).
struct PhaserSetting {
    static constexpr std::size_t stages = 0;    // in pairs: 0 is two of them
    static constexpr std::size_t frequency = 1; // Hz
    static constexpr std::size_t depth = 2;     // octaves, of the LFO
    static constexpr std::size_t follow = 3;    // percent of four octaves, of the envelope
    static constexpr std::size_t feedback = 4;  // percent
    static constexpr std::size_t lfo_waveform = 5; // as the filter's, in this order
    static constexpr std::size_t lfo_synced = 6;
    static constexpr std::size_t lfo_cycle = 7;
    static constexpr std::size_t lfo_rate = 8;
    static constexpr std::size_t lfo_phase = 9; // in degrees, of the right side
    static constexpr std::size_t mix = 10;       // percent
    static constexpr std::size_t count = 11;
    static constexpr std::size_t most_pairs = 6;
};

// The flanger's settings (FLA-1..2, FX-4, FX-10).
struct FlangerSetting {
    static constexpr std::size_t delay = 0; // ms, as is the depth
    static constexpr std::size_t depth = 1;
    static constexpr std::size_t feedback = 2;     // percent
    static constexpr std::size_t through_zero = 3; // whether the dry sound is late (FLA-1)
    static constexpr std::size_t lfo_waveform = 4; // as the filter's, in this order
    static constexpr std::size_t lfo_synced = 5;
    static constexpr std::size_t lfo_cycle = 6;
    static constexpr std::size_t lfo_rate = 7;
    static constexpr std::size_t lfo_phase = 8; // in degrees, of the right side
    static constexpr std::size_t mix = 9;       // percent
    static constexpr std::size_t count = 10;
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
