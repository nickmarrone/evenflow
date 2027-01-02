// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/effects.hpp>

#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/mixer.hpp>

#include "scale_table.hpp"
#include "json.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace evenflow::engine {
namespace {

constexpr double silence_db = -std::numeric_limits<double>::infinity();

constexpr std::array<EffectSettingChoice, UtilitySides::count> utility_sides{{
    {.word = "stereo", .name = "Stereo"},
    {.word = "left", .name = "Left to both"},
    {.word = "right", .name = "Right to both"},
    {.word = "swapped", .name = "Swapped"},
    {.word = "mono", .name = "Mono"},
}};

constexpr std::array<EffectSettingChoice, DetectChoice::count> detect_choices{{
    {.word = "peak", .name = "Peak"},
    {.word = "rms", .name = "RMS"},
}};

constexpr std::array<EffectSettingChoice, LookAheadChoice::count> look_ahead_choices{{
    {.word = "off", .name = "Off"},
    {.word = "1", .name = "1 ms"},
    {.word = "5", .name = "5 ms"},
    {.word = "10", .name = "10 ms"},
}};

constexpr std::array<EffectSetting, UtilitySetting::count> utility_settings{{
    {.key = "sides",
     .name = "Sides",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(UtilitySides::count - 1),
     .choices = utility_sides},
    {.key = "phase_left", .name = "Phase Left", .type = EffectSetting::Type::flag},
    {.key = "phase_right", .name = "Phase Right", .type = EffectSetting::Type::flag},
    {.key = "width", .name = "Width", .max = 200.0, .initial = 100.0, .unit = "%"},
    {.key = "gain",
     .name = "Gain",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 24.0,
     .unit = "dB",
     .decimals = 1},
}};

constexpr std::array<EffectSettingChoice, EqSlope::count> eq_slopes{{
    {.word = "24", .name = "24 dB/oct"},
    {.word = "48", .name = "48 dB/oct"},
}};

constexpr std::array<EffectSetting, EqSetting::count> eq_settings{{
    {.key = "low",
     .name = "Low",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 6.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "mid",
     .name = "Mid",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 6.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "high",
     .name = "High",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 6.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "low_kill", .name = "Kill Low", .type = EffectSetting::Type::flag},
    {.key = "mid_kill", .name = "Kill Mid", .type = EffectSetting::Type::flag},
    {.key = "high_kill", .name = "Kill High", .type = EffectSetting::Type::flag},
    {.key = "low_split",
     .name = "Low Split",
     .type = EffectSetting::Type::number,
     .min = 50.0,
     .max = 1000.0,
     .initial = 250.0,
     .unit = "Hz",
     .decimals = 0,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "high_split",
     .name = "High Split",
     .type = EffectSetting::Type::number,
     .min = 1000.0,
     .max = 12000.0,
     .initial = 2500.0,
     .unit = "Hz",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "slope",
     .name = "Slope",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(EqSlope::count - 1),
     .choices = eq_slopes},
}};

constexpr std::array<EffectSettingChoice, ParametricEqTypes::count> parametric_eq_types{{
    {.word = "bell", .name = "Bell"},
    {.word = "low_shelf", .name = "Low Shelf"},
    {.word = "high_shelf", .name = "High Shelf"},
    {.word = "low_cut_12", .name = "Low Cut 12"},
    {.word = "low_cut_24", .name = "Low Cut 24"},
    {.word = "low_cut_48", .name = "Low Cut 48"},
    {.word = "high_cut_12", .name = "High Cut 12"},
    {.word = "high_cut_24", .name = "High Cut 24"},
    {.word = "high_cut_48", .name = "High Cut 48"},
    {.word = "notch", .name = "Notch"},
}};

constexpr std::array<EffectSettingChoice, ParametricEqSides::count> parametric_eq_sides{{
    {.word = "both", .name = "Both"},
    {.word = "left", .name = "Left"},
    {.word = "right", .name = "Right"},
    {.word = "mid", .name = "Mid"},
    {.word = "side", .name = "Side"},
}};

#define EVENFLOW_PARAMETRIC_EQ_BAND(N, TYPE, FREQ)                                          \
    {.key = "band" #N "_on",                                                               \
         .name = #N " On",                                                                  \
         .type = EffectSetting::Type::flag,                                                 \
         .starts_group = true},                                                               \
        {.key = "band" #N "_type",                                                          \
         .name = #N " Type",                                                                \
         .type = EffectSetting::Type::list,                                                 \
         .max = static_cast<double>(ParametricEqTypes::count - 1),                          \
         .initial = TYPE,                                                                   \
         .choices = parametric_eq_types},                                                   \
        {.key = "band" #N "_frequency",                                                     \
         .name = #N " Freq",                                                                \
         .type = EffectSetting::Type::number,                                               \
         .min = 20.0,                                                                       \
         .max = 20000.0,                                                                    \
         .initial = FREQ,                                                                   \
         .unit = "Hz",                                                                      \
         .curve = EffectSetting::Curve::logarithmic},                                       \
        {.key = "band" #N "_gain",                                                          \
         .name = #N " Gain",                                                                \
         .type = EffectSetting::Type::number,                                               \
         .min = -18.0,                                                                      \
         .max = 18.0,                                                                       \
         .initial = 0.0,                                                                    \
         .unit = "dB",                                                                      \
         .decimals = 1},                                                                    \
        {.key = "band" #N "_q",                                                             \
         .name = #N " Q",                                                                   \
         .type = EffectSetting::Type::number,                                               \
         .min = 0.1,                                                                        \
         .max = 18.0,                                                                       \
         .initial = 0.71,                                                                   \
         .decimals = 2,                                                                     \
         .curve = EffectSetting::Curve::logarithmic},                                       \
        {.key = "band" #N "_sides",                                                         \
         .name = #N " Sides",                                                               \
         .type = EffectSetting::Type::list,                                                 \
         .max = static_cast<double>(ParametricEqSides::count - 1),                          \
         .choices = parametric_eq_sides},

constexpr std::array<EffectSetting, ParametricEqSetting::count> parametric_eq_settings{{
    EVENFLOW_PARAMETRIC_EQ_BAND(1, 4, 30.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(2, 1, 100.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(3, 0, 250.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(4, 0, 800.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(5, 0, 2500.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(6, 0, 6000.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(7, 2, 10000.0)
    EVENFLOW_PARAMETRIC_EQ_BAND(8, 7, 18000.0)
    {.key = "output",
     .name = "Output",
     .type = EffectSetting::Type::number,
     .min = -18.0,
     .max = 18.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1,
     .starts_group = true},
}};

#undef EVENFLOW_PARAMETRIC_EQ_BAND

constexpr std::array<EffectSettingChoice, DelayNote::count> delay_notes{{
    {.word = "1/16t", .name = "1/16 triplet"},
    {.word = "1/16", .name = "1/16"},
    {.word = "1/8t", .name = "1/8 triplet"},
    {.word = "1/16d", .name = "1/16 dotted"},
    {.word = "1/8", .name = "1/8"},
    {.word = "1/4t", .name = "1/4 triplet"},
    {.word = "1/8d", .name = "1/8 dotted"},
    {.word = "1/4", .name = "1/4"},
    {.word = "5/16", .name = "5/16"},
    {.word = "1/2t", .name = "1/2 triplet"},
    {.word = "1/4d", .name = "1/4 dotted"},
    {.word = "7/16", .name = "7/16"},
    {.word = "1/2", .name = "1/2"},
    {.word = "9/16", .name = "9/16"},
    {.word = "5/8", .name = "5/8"},
    {.word = "11/16", .name = "11/16"},
    {.word = "1/2d", .name = "1/2 dotted"},
    {.word = "13/16", .name = "13/16"},
    {.word = "7/8", .name = "7/8"},
    {.word = "15/16", .name = "15/16"},
    {.word = "1/1", .name = "1/1"},
}};

constexpr std::array<EffectSettingChoice, DelayChange::count> delay_changes{{
    {.word = "glide", .name = "Glide"},
    {.word = "fade", .name = "Fade"},
}};

constexpr std::array<EffectSetting, ReverbSetting::count> reverb_settings{{
    {.key = "pre_delay",
     .name = "Pre-delay",
     .max = 500.0,
     .initial = 10.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::cubic},
    {.key = "size", .name = "Size", .max = 100.0, .initial = 50.0, .unit = "%"},
    {.key = "decay",
     .name = "Decay",
     .min = 0.1,
     .max = 60.0,
     .initial = 2.0,
     .unit = "s",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "early",
     .name = "Early",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 6.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "density", .name = "Density", .max = 100.0, .initial = 80.0, .unit = "%"},
    {.key = "damping_low",
     .name = "Damping Low",
     .min = 0.25,
     .max = 4.0,
     .initial = 1.0,
     .unit = "\u00d7",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic,
     .starts_group = true},
    {.key = "damping_low_frequency",
     .name = "Damping Low Freq",
     .min = 20.0,
     .max = 1000.0,
     .initial = 200.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "damping_high",
     .name = "Damping High",
     .min = 0.25,
     .max = 8.0,
     .initial = 2.0,
     .unit = "\u00d7",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "damping_high_frequency",
     .name = "Damping High Freq",
     .min = 1000.0,
     .max = 20000.0,
     .initial = 5000.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "low_cut",
     .name = "Low Cut",
     .min = 20.0,
     .max = 5000.0,
     .initial = 20.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic,
     .starts_group = true},
    {.key = "high_cut",
     .name = "High Cut",
     .min = 200.0,
     .max = 20000.0,
     .initial = 20000.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "width", .name = "Width", .max = 100.0, .initial = 100.0, .unit = "%"},
    {.key = "freeze",
     .name = "Freeze",
     .type = EffectSetting::Type::flag,
     .ends_when_off = true},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 100.0, .unit = "%"},
}};

constexpr std::array<EffectSetting, DelaySetting::count> delay_settings{{
    {.key = "synced", .name = "Sync", .type = EffectSetting::Type::flag, .initial = 1.0},
    {.key = "linked", .name = "Link", .type = EffectSetting::Type::flag, .initial = 1.0},
    {.key = "left_note",
     .name = "Left Note",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(DelayNote::count - 1),
     .initial = static_cast<double>(DelayNote::eighth_dotted),
     .choices = delay_notes},
    {.key = "right_note",
     .name = "Right Note",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(DelayNote::count - 1),
     .initial = static_cast<double>(DelayNote::eighth_dotted),
     .choices = delay_notes},
    {.key = "left_time",
     .name = "Left Time",
     .min = 1.0,
     .max = 5000.0,
     .initial = 250.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "right_time",
     .name = "Right Time",
     .min = 1.0,
     .max = 5000.0,
     .initial = 250.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "offset", .name = "Offset", .min = -33.0, .max = 33.0, .unit = "%"},
    {.key = "change",
     .name = "Change",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(DelayChange::count - 1),
     .initial = static_cast<double>(DelayChange::glide),
     .choices = delay_changes},
    {.key = "ping_pong", .name = "Ping-pong", .type = EffectSetting::Type::flag},
    {.key = "feedback",
     .name = "Feedback",
     .min = 0.0,
     .max = 110.0,
     .initial = 40.0,
     .unit = "%"},
    {.key = "low_cut", .name = "Low Cut", .type = EffectSetting::Type::flag},
    {.key = "low_cut_frequency",
     .name = "Low Cut Freq",
     .min = 20.0,
     .max = 5000.0,
     .initial = 100.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "high_cut", .name = "High Cut", .type = EffectSetting::Type::flag},
    {.key = "high_cut_frequency",
     .name = "High Cut Freq",
     .min = 200.0,
     .max = 20000.0,
     .initial = 8000.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "freeze",
     .name = "Freeze",
     .type = EffectSetting::Type::flag,
     .ends_when_off = true},
    {.key = "mix", .name = "Mix", .min = 0.0, .max = 100.0, .initial = 100.0, .unit = "%"},
}};

constexpr std::array<EffectSettingChoice, FilterType::count> filter_types{{
    {.word = "low_pass", .name = "Low Pass"},
    {.word = "high_pass", .name = "High Pass"},
    {.word = "band_pass", .name = "Band Pass"},
    {.word = "notch", .name = "Notch"},
}};

constexpr std::array<EffectSettingChoice, FilterSlope::count> filter_slopes{{
    {.word = "12", .name = "12 dB/oct"},
    {.word = "24", .name = "24 dB/oct"},
}};

constexpr std::array<EffectSettingChoice, lfo_waveform_words.size()> filter_waveforms{{
    {.word = lfo_waveform_words[0].word, .name = "Sine"},
    {.word = lfo_waveform_words[1].word, .name = "Triangle"},
    {.word = lfo_waveform_words[2].word, .name = "Ramp Up"},
    {.word = lfo_waveform_words[3].word, .name = "Ramp Down"},
    {.word = lfo_waveform_words[4].word, .name = "Square"},
    {.word = lfo_waveform_words[5].word, .name = "Random"},
}};

constexpr auto filter_cycle_choices()
{
    std::array<EffectSettingChoice, lfo_cycle_words.size()> choices{};
    for (std::size_t n = 0; n < choices.size(); ++n) {
        choices[n] = {.word = lfo_cycle_words[n].word, .name = lfo_cycle_words[n].word};
    }
    return choices;
}
constexpr std::array<EffectSettingChoice, lfo_cycle_words.size()> filter_cycles =
    filter_cycle_choices();

constexpr auto length_choices()
{
    std::array<EffectSettingChoice, NoteLengthSetting::notes> choices{};
    for (std::size_t n = 0; n < choices.size(); ++n) {
        choices[n] = filter_cycles[n + NoteLengthSetting::first_note];
    }
    return choices;
}
constexpr std::array<EffectSettingChoice, NoteLengthSetting::notes> note_lengths =
    length_choices();
constexpr std::array<EffectSettingChoice, 3> length_units{{
    {.word = "note", .name = "Note"},
    {.word = "time", .name = "Time"},
    {.word = "share", .name = "Share"},
}};

constexpr std::array<EffectSetting, NoteLengthSetting::count> note_length_settings{{
    {.key = "unit",
     .name = "Length",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(length_units.size() - 1),
     .choices = length_units},
    {.key = "note",
     .name = "Note",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(note_lengths.size() - 1),
     .initial = 6.0, // 1/16
     .choices = note_lengths},
    {.key = "time",
     .name = "Time",
     .min = 1.0,
     .max = 10000.0,
     .initial = 100.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "share",
     .name = "Share",
     .min = 1.0,
     .max = 400.0,
     .initial = 100.0,
     .unit = "%"},
    {.key = "at_release", .name = "At Release", .type = EffectSetting::Type::flag},
}};

constexpr std::array<EffectSettingChoice, 8> arpeggiator_orders{{
    {.word = "up", .name = "Up"},
    {.word = "down", .name = "Down"},
    {.word = "up_and_down", .name = "Up and down"},
    {.word = "down_and_up", .name = "Down and up"},
    {.word = "as_played", .name = "As played"},
    {.word = "together", .name = "Together"},
    {.word = "random", .name = "Random"},
    {.word = "walk", .name = "Walk"},
}};
constexpr std::array<EffectSettingChoice, 2> rate_units{{
    {.word = "note", .name = "Note"},
    {.word = "time", .name = "Time"},
}};
constexpr std::array<EffectSettingChoice, 3> arpeggiator_starts{{
    {.word = "first_key", .name = "With the first key"},
    {.word = "every_key", .name = "With every key"},
    {.word = "bar", .name = "With the bar"},
}};
constexpr std::array<EffectSettingChoice, ArpeggiatorSetting::notes> arpeggiator_notes = [] {
    std::array<EffectSettingChoice, ArpeggiatorSetting::notes> all{};
    for (std::size_t n = 0; n < all.size(); ++n) {
        all[n] = {.word = lfo_cycle_words[n].word, .name = lfo_cycle_words[n].word};
    }
    return all;
}();

// The keys and the names of what each step of the pattern has: "step_7_velocity", "Step 7
// Velocity".
struct StepText {
    std::array<char, 20> text{};
    std::size_t size = 0;

    constexpr void add(std::string_view more)
    {
        for (const char each : more) {
            text[size++] = each;
        }
    }
    [[nodiscard]] constexpr std::string_view view() const { return {text.data(), size}; }
};
constexpr StepText step_text(std::string_view step, std::size_t number, std::string_view what)
{
    StepText made;
    made.add(step);
    const std::array<char, 2> digits{static_cast<char>('0' + number / 10),
                                     static_cast<char>('0' + number % 10)};
    made.add(std::string_view(digits.data(), 2).substr(number < 10 ? 1 : 0));
    made.add(what);
    return made;
}
template <std::size_t Size>
constexpr auto step_texts(std::string_view step,
                          const std::array<std::string_view, Size>& what)
{
    std::array<StepText, ArpeggiatorSetting::most_steps * Size> all{};
    for (std::size_t n = 0; n < all.size(); ++n) {
        all[n] = step_text(step, n / Size + 1, what[n % Size]);
    }
    return all;
}
constexpr auto step_keys = step_texts(
    "step_", std::array<std::string_view, 4>{"_on", "_velocity", "_octave", "_tie"});
constexpr auto step_names =
    step_texts("Step ", std::array<std::string_view, 4>{"", " Velocity", " Octave", " Tie"});

constexpr std::array<EffectSetting, ArpeggiatorSetting::count> arpeggiator_settings = [] {
    using A = ArpeggiatorSetting;
    using Type = EffectSetting::Type;
    std::array<EffectSetting, A::count> all{};
    all[A::order] = {.key = "order",
                     .name = "Order",
                     .type = Type::list,
                     .max = static_cast<double>(arpeggiator_orders.size() - 1),
                     .choices = arpeggiator_orders};
    all[A::octaves] = {.key = "octaves", .name = "Octaves", .min = 1.0, .max = 4.0, .initial = 1.0};
    all[A::unit] = {.key = "unit",
                    .name = "Rate In",
                    .type = Type::list,
                    .max = static_cast<double>(rate_units.size() - 1),
                    .choices = rate_units};
    all[A::note] = {.key = "note",
                    .name = "Rate",
                    .type = Type::list,
                    .max = static_cast<double>(arpeggiator_notes.size() - 1),
                    .initial = 7.0, // 1/16
                    .choices = arpeggiator_notes};
    all[A::milliseconds] = {.key = "time",
                            .name = "Time",
                            .min = 10.0,
                            .max = 1000.0,
                            .initial = 125.0,
                            .unit = "ms",
                            .curve = EffectSetting::Curve::logarithmic};
    all[A::gate] = {
        .key = "gate", .name = "Gate", .min = 1.0, .max = 200.0, .initial = 80.0, .unit = "%"};
    all[A::swing] = {
        .key = "swing", .name = "Swing", .min = 50.0, .max = 75.0, .initial = 50.0, .unit = "%"};
    all[A::repeats] = {.key = "repeats", .name = "Repeats", .min = 1.0, .max = 8.0, .initial = 1.0};
    all[A::hold] = {.key = "hold", .name = "Hold", .type = Type::flag};
    all[A::start_again] = {.key = "start_again",
                           .name = "Start Again",
                           .type = Type::list,
                           .max = static_cast<double>(arpeggiator_starts.size() - 1),
                           .initial = static_cast<double>(A::with_bar),
                           .choices = arpeggiator_starts};
    all[A::pattern] = {.key = "pattern", .name = "Pattern", .type = Type::flag};
    all[A::steps] = {.key = "steps",
                     .name = "Steps",
                     .min = 1.0,
                     .max = static_cast<double>(A::most_steps),
                     .initial = 16.0};
    for (std::size_t n = 0; n < step_keys.size(); ++n) {
        EffectSetting& each = all[A::first_step + n];
        each = {.key = step_keys[n].view(), .name = step_names[n].view(), .modulated = false};
        switch (n % A::step_values) {
        case A::step_on:
            each.type = Type::flag;
            each.initial = 1.0;
            break;
        case A::step_velocity:
            each.min = 1.0;
            each.max = 200.0;
            each.initial = 100.0;
            each.unit = "%";
            break;
        case A::step_octave:
            each.min = -3.0;
            each.max = 3.0;
            break;
        default: each.type = Type::flag; break;
        }
    }
    return all;
}();

// The scale of Chord, Scale and Random: the first of the table, or the user's own.
constexpr std::array<EffectSettingChoice, Scale::pitches> root_choices = [] {
    std::array<EffectSettingChoice, Scale::pitches> all{};
    for (std::size_t n = 0; n < all.size(); ++n) {
        all[n] = {.word = scale_roots[n], .name = scale_roots[n]};
    }
    return all;
}();
constexpr std::array<EffectSettingChoice, scale_table.size() + 1> scale_choices = [] {
    std::array<EffectSettingChoice, scale_table.size() + 1> all{};
    for (std::size_t n = 0; n < scale_table.size(); ++n) {
        all[n] = {.word = scale_table[n].name, .name = scale_table[n].name};
    }
    all.back() = {.word = "own", .name = "Own choice"};
    return all;
}();
constexpr std::array<std::string_view, Scale::pitches> own_keys{
    "own_0", "own_1", "own_2", "own_3", "own_4", "own_5",
    "own_6", "own_7", "own_8", "own_9", "own_10", "own_11"};
constexpr std::array<std::string_view, Scale::pitches> own_names{
    "Own Root", "Own +1", "Own +2", "Own +3", "Own +4", "Own +5",
    "Own +6",   "Own +7", "Own +8", "Own +9", "Own +10", "Own +11"};

template <std::size_t Size>
constexpr void add_scale(std::array<EffectSetting, Size>& all, std::size_t from)
{
    all[from + EffectScaleSetting::root] = {.key = "root",
                                            .name = "Root",
                                            .type = EffectSetting::Type::list,
                                            .max = static_cast<double>(root_choices.size() - 1),
                                            .choices = root_choices};
    all[from + EffectScaleSetting::name] = {.key = "scale",
                                            .name = "Scale",
                                            .type = EffectSetting::Type::list,
                                            .max = static_cast<double>(scale_choices.size() - 1),
                                            .choices = scale_choices};
    for (std::size_t n = 0; n < own_keys.size(); ++n) {
        all[from + EffectScaleSetting::own + n] = {
            .key = own_keys[n],
            .name = own_names[n],
            .type = EffectSetting::Type::flag,
            .initial = (static_cast<unsigned>(scale_table[0].steps) >> n & 1U) != 0 ? 1.0 : 0.0,
            .modulated = false};
    }
}

constexpr std::array<EffectSettingChoice, 2> strum_directions{{
    {.word = "upward", .name = "Upward"},
    {.word = "downward", .name = "Downward"},
}};
constexpr auto chord_keys =
    step_texts("note_", std::array<std::string_view, 3>{"_on", "_interval", "_velocity"});
constexpr auto chord_names =
    step_texts("Note ", std::array<std::string_view, 3>{"", " Interval", " Velocity"});

constexpr std::array<EffectSetting, ChordSetting::count> chord_settings = [] {
    using C = ChordSetting;
    using Type = EffectSetting::Type;
    std::array<EffectSetting, C::count> all{};
    all[C::in_scale] = {.key = "in_scale", .name = "In Scale", .type = Type::flag};
    all[C::strum] = {.key = "strum", .name = "Strum", .max = 400.0, .unit = "ms"};
    all[C::direction] = {.key = "direction",
                         .name = "Strum Direction",
                         .type = Type::list,
                         .max = 1.0,
                         .choices = strum_directions};
    for (std::size_t n = 0; n < C::most_notes; ++n) {
        const auto text = [n](const auto& of, std::size_t value) {
            return of[n * C::note_values + value].view();
        };
        // A major triad at first.
        all[C::of_note(n, C::note_on)] = {.key = text(chord_keys, C::note_on),
                                          .name = text(chord_names, C::note_on),
                                          .type = Type::flag,
                                          .initial = n < 2 ? 1.0 : 0.0,
                                          .starts_group = true};
        all[C::of_note(n, C::note_interval)] = {
            .key = text(chord_keys, C::note_interval),
            .name = text(chord_names, C::note_interval),
            .min = -36.0,
            .max = 36.0,
            .initial = n == 0 ? 4.0 : n == 1 ? 7.0 : 12.0};
        all[C::of_note(n, C::note_velocity)] = {.key = text(chord_keys, C::note_velocity),
                                                .name = text(chord_names, C::note_velocity),
                                                .min = 1.0,
                                                .max = 200.0,
                                                .initial = 100.0,
                                                .unit = "%"};
    }
    add_scale(all, C::scale);
    return all;
}();

constexpr std::array<EffectSettingChoice, 2> beside_scale{{
    {.word = "moved", .name = "Moved"},
    {.word = "left_out", .name = "Left out"},
}};
constexpr std::array<EffectSetting, ScaleSetting::count> scale_settings = [] {
    using S = ScaleSetting;
    std::array<EffectSetting, S::count> all{};
    all[S::others] = {.key = "others",
                      .name = "Other Notes",
                      .type = EffectSetting::Type::list,
                      .max = 1.0,
                      .choices = beside_scale};
    all[S::transpose] = {
        .key = "transpose", .name = "Transpose", .min = -36.0, .max = 36.0, .unit = "st"};
    all[S::transpose_first] = {.key = "transpose_first",
                               .name = "Transpose First",
                               .type = EffectSetting::Type::flag};
    add_scale(all, S::scale);
    return all;
}();

constexpr std::array<EffectSettingChoice, 3> random_directions{{
    {.word = "upward", .name = "Upward"},
    {.word = "downward", .name = "Downward"},
    {.word = "both", .name = "Both"},
}};
constexpr std::array<EffectSetting, NoteRandomSetting::count> random_settings = [] {
    using R = NoteRandomSetting;
    using Type = EffectSetting::Type;
    std::array<EffectSetting, R::count> all{};
    all[R::pitch] = {.key = "pitch", .name = "Pitch", .max = 24.0, .initial = 12.0};
    all[R::pitch_chance] = {.key = "pitch_chance", .name = "Pitch Chance", .max = 100.0, .unit = "%"};
    all[R::pitch_direction] = {.key = "pitch_direction",
                               .name = "Pitch Direction",
                               .type = Type::list,
                               .max = 2.0,
                               .initial = static_cast<double>(R::both),
                               .choices = random_directions};
    all[R::in_scale] = {.key = "in_scale", .name = "In Scale", .type = Type::flag};
    all[R::velocity] = {.key = "velocity", .name = "Velocity", .max = 127.0};
    all[R::velocity_direction] = {.key = "velocity_direction",
                                  .name = "Velocity Direction",
                                  .type = Type::list,
                                  .max = 2.0,
                                  .initial = static_cast<double>(R::both),
                                  .choices = random_directions};
    all[R::drop] = {.key = "drop", .name = "Drop", .max = 100.0, .unit = "%"};
    add_scale(all, R::scale);
    return all;
}();

constexpr std::array<EffectSettingChoice, 2> velocity_modes{{
    {.word = "curve", .name = "Curve"},
    {.word = "fixed", .name = "Fixed"},
}};
constexpr std::array<EffectSetting, VelocitySetting::count> velocity_settings{{
    {.key = "mode",
     .name = "Mode",
     .type = EffectSetting::Type::list,
     .max = 1.0,
     .choices = velocity_modes},
    {.key = "low", .name = "Low", .min = 1.0, .max = 127.0, .initial = 1.0},
    {.key = "high", .name = "High", .min = 1.0, .max = 127.0, .initial = 127.0},
    {.key = "curve", .name = "Curve", .min = -100.0, .max = 100.0, .unit = "%"},
    {.key = "value", .name = "Value", .min = 1.0, .max = 127.0, .initial = 100.0},
}};

// 1 bar is the default cycle (LFO-3).
constexpr double default_cycle = 18.0;

// The LFO inside an effect (FLT-5, FX-10).
constexpr EffectSetting lfo_waveform_setting{
    .key = "lfo_waveform",
    .name = "LFO Wave",
    .type = EffectSetting::Type::list,
    .max = static_cast<double>(lfo_waveform_words.size() - 1),
    .choices = filter_waveforms,
};
constexpr EffectSetting lfo_synced_setting{
    .key = "lfo_synced",
    .name = "LFO Sync",
    .type = EffectSetting::Type::flag,
    .initial = 1.0,
};
constexpr EffectSetting lfo_cycle_setting{
    .key = "lfo_cycle",
    .name = "LFO Cycle",
    .type = EffectSetting::Type::list,
    .max = static_cast<double>(lfo_cycle_words.size() - 1),
    .initial = default_cycle,
    .choices = filter_cycles,
};
constexpr EffectSetting lfo_rate_setting{
    .key = "lfo_rate",
    .name = "LFO Rate",
    .min = 0.01,
    .max = 400.0,
    .initial = 1.0,
    .unit = "Hz",
    .decimals = 2,
    .curve = EffectSetting::Curve::logarithmic,
};

constexpr std::array<EffectSetting, FilterSetting::count> filter_settings{{
    {.key = "type",
     .name = "Type",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(FilterType::count - 1),
     .choices = filter_types},
    {.key = "slope",
     .name = "Slope",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(FilterSlope::count - 1),
     .initial = static_cast<double>(FilterSlope::twenty_four),
     .choices = filter_slopes},
    {.key = "frequency",
     .name = "Frequency",
     .min = 20.0,
     .max = 20000.0,
     .initial = 20000.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "resonance",
     .name = "Resonance",
     .max = 100.0,
     .unit = "%"},
    {.key = "drive",
     .name = "Drive",
     .max = 24.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "envelope",
     .name = "Envelope",
     .min = -8.0,
     .max = 8.0,
     .unit = "oct",
     .decimals = 2,
     .curve = EffectSetting::Curve::centred_cubic},
    {.key = "attack",
     .name = "Attack",
     .max = 5000.0,
     .initial = 5.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::cubic},
    {.key = "release",
     .name = "Release",
     .max = 5000.0,
     .initial = 150.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::cubic},
    {.key = "lfo",
     .name = "LFO",
     .max = 8.0,
     .unit = "oct",
     .decimals = 2,
     .curve = EffectSetting::Curve::cubic},
    lfo_waveform_setting,
    lfo_synced_setting,
    lfo_cycle_setting,
    lfo_rate_setting,
    {.key = "lfo_phase",
     .name = "Stereo Phase",
     .max = 360.0,
     .unit = "\u00b0"},
    {.key = "mix",
     .name = "Mix",
     .max = 100.0,
     .initial = 100.0,
     .unit = "%"},
    {.key = "sidechain_mix",
     .name = "Sidechain Mix",
     .max = 100.0,
     .initial = 100.0,
     .unit = "%"},
}};

constexpr std::array<EffectSetting, CompressorSetting::count> compressor_settings{{
    {.key = "threshold",
     .name = "Threshold",
     .min = -60.0,
     .max = 0.0,
     .initial = -20.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "ratio",
     .name = "Ratio",
     .min = 1.0,
     .max = 20.0,
     .initial = 4.0,
     .unit = ":1",
     .decimals = 1,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "limit", .name = "Ratio inf:1", .type = EffectSetting::Type::flag},
    {.key = "knee",
     .name = "Knee",
     .min = 0.0,
     .max = 24.0,
     .initial = 6.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "attack",
     .name = "Attack",
     .min = 0.05,
     .max = 300.0,
     .initial = 10.0,
     .unit = "ms",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "release",
     .name = "Release",
     .min = 5.0,
     .max = 3000.0,
     .initial = 100.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "release_auto", .name = "Auto Release", .type = EffectSetting::Type::flag},
    {.key = "detect",
     .name = "Detect",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(DetectChoice::count - 1),
     .choices = detect_choices},
    {.key = "makeup",
     .name = "Make-up",
     .min = -12.0,
     .max = 24.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "makeup_auto", .name = "Auto Make-up", .type = EffectSetting::Type::flag},
    {.key = "look_ahead",
     .name = "Look Ahead",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(LookAheadChoice::count - 1),
     .choices = look_ahead_choices,
     .modulated = false},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 100.0, .unit = "%"},
    {.key = "sidechain_mix",
     .name = "Sidechain Mix",
     .max = 100.0,
     .initial = 100.0,
     .unit = "%"},
    {.key = "sidechain_low_cut", .name = "Sidechain Low Cut", .type = EffectSetting::Type::flag},
    {.key = "sidechain_low_cut_frequency",
     .name = "Sidechain Low Cut Freq",
     .min = 20.0,
     .max = 5000.0,
     .initial = 100.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "sidechain_high_cut", .name = "Sidechain High Cut", .type = EffectSetting::Type::flag},
    {.key = "sidechain_high_cut_frequency",
     .name = "Sidechain High Cut Freq",
     .min = 200.0,
     .max = 20000.0,
     .initial = 8000.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
}};

constexpr std::array<EffectSettingChoice, LimiterLookAhead::count> limiter_look_ahead_choices{{
    {.word = "1", .name = "1 ms"},
    {.word = "3", .name = "3 ms"},
    {.word = "5", .name = "5 ms"},
}};

constexpr std::array<EffectSetting, LimiterSetting::count> limiter_settings{{
    {.key = "gain", .name = "Gain", .max = 24.0, .unit = "dB", .decimals = 1},
    {.key = "ceiling",
     .name = "Ceiling",
     .min = -24.0,
     .max = 0.0,
     .initial = -0.3,
     .unit = "dB",
     .decimals = 1},
    {.key = "release",
     .name = "Release",
     .min = 1.0,
     .max = 1000.0,
     .initial = 100.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "release_auto",
     .name = "Auto Release",
     .type = EffectSetting::Type::flag,
     .initial = 1.0},
    {.key = "between",
     .name = "Between Samples",
     .type = EffectSetting::Type::flag,
     .initial = 1.0},
    {.key = "look_ahead",
     .name = "Look Ahead",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(LimiterLookAhead::count - 1),
     .initial = static_cast<double>(LimiterLookAhead::three_ms),
     .choices = limiter_look_ahead_choices,
     .modulated = false},
    {.key = "link", .name = "Link", .max = 100.0, .initial = 100.0, .unit = "%"},
}};

constexpr std::array<EffectSettingChoice, GateLookAhead::count> gate_look_ahead_choices{{
    {.word = "off", .name = "Off"},
    {.word = "1", .name = "1 ms"},
    {.word = "5", .name = "5 ms"},
}};

constexpr std::array<EffectSetting, GateSetting::count> gate_settings{{
    {.key = "threshold",
     .name = "Threshold",
     .min = -80.0,
     .max = 0.0,
     .initial = -40.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "hysteresis",
     .name = "Hysteresis",
     .max = 24.0,
     .initial = 4.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "range",
     .name = "Range",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 0.0,
     .initial = silence_db,
     .unit = "dB",
     .decimals = 1},
    {.key = "attack",
     .name = "Attack",
     .min = 0.02,
     .max = 100.0,
     .initial = 0.5,
     .unit = "ms",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "hold",
     .name = "Hold",
     .max = 1000.0,
     .initial = 50.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::cubic},
    {.key = "release",
     .name = "Release",
     .min = 1.0,
     .max = 3000.0,
     .initial = 150.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "look_ahead",
     .name = "Look Ahead",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(GateLookAhead::count - 1),
     .choices = gate_look_ahead_choices,
     .modulated = false},
    {.key = "turn_over", .name = "Turn Over", .type = EffectSetting::Type::flag},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 100.0, .unit = "%"},
    {.key = "sidechain_mix",
     .name = "Sidechain Mix",
     .max = 100.0,
     .initial = 100.0,
     .unit = "%"},
    {.key = "sidechain_low_cut", .name = "Sidechain Low Cut", .type = EffectSetting::Type::flag},
    {.key = "sidechain_low_cut_frequency",
     .name = "Sidechain Low Cut Freq",
     .min = 20.0,
     .max = 5000.0,
     .initial = 100.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "sidechain_high_cut", .name = "Sidechain High Cut", .type = EffectSetting::Type::flag},
    {.key = "sidechain_high_cut_frequency",
     .name = "Sidechain High Cut Freq",
     .min = 200.0,
     .max = 20000.0,
     .initial = 8000.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
}};

constexpr std::array<EffectSettingChoice, EffectQuality::count> quality_choices{{
    {.word = "live", .name = "Live"},
    {.word = "2", .name = "2x"},
    {.word = "4", .name = "4x"},
    {.word = "8", .name = "8x"},
}};

constexpr std::array<EffectSettingChoice, ShapeCurve::count> curve_choices{{
    {.word = "soft", .name = "Soft"},
    {.word = "tape", .name = "Tape"},
    {.word = "tube", .name = "Tube"},
    {.word = "hard", .name = "Hard"},
    {.word = "fold", .name = "Fold"},
    {.word = "sine", .name = "Sine"},
}};

constexpr std::array<EffectSettingChoice, DistortionSpeaker::count> speaker_choices{{
    {.word = "off", .name = "Off"},
    {.word = "small_box", .name = "Small Box"},
    {.word = "open_back", .name = "Open Back"},
    {.word = "tall_stack", .name = "Tall Stack"},
}};

constexpr std::array<EffectSetting, SaturatorSetting::count> saturator_settings{{
    {.key = "drive",
     .name = "Drive",
     .min = -12.0,
     .max = 36.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "colour",
     .name = "Colour",
     .min = -100.0,
     .max = 100.0,
     .initial = 0.0,
     .unit = "%"},
    {.key = "bias",
     .name = "Bias",
     .min = -100.0,
     .max = 100.0,
     .initial = 0.0,
     .unit = "%"},
    {.key = "curve",
     .name = "Curve",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(ShapeCurve::count - 1),
     .choices = curve_choices},
    {.key = "same_loudness", .name = "Same Loudness", .type = EffectSetting::Type::flag, .initial = 1.0},
    {.key = "output",
     .name = "Output",
     .min = -24.0,
     .max = 24.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "quality",
     .name = "Quality",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(EffectQuality::count - 1),
     .initial = static_cast<double>(EffectQuality::four_times),
     .choices = quality_choices,
     .modulated = false},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 100.0, .unit = "%"},
}};

constexpr std::array<EffectSettingChoice, ClassicFilterCharacter::count> character_choices{{
    {.word = "ladder", .name = "Ladder"},
    {.word = "twin", .name = "Twin"},
    {.word = "sweep", .name = "Sweep"},
    {.word = "smooth_ladder", .name = "Smooth Ladder"},
    {.word = "four_stage", .name = "Four Stage"},
    {.word = "low_pass_gate", .name = "Low Pass Gate"},
    {.word = "diode_ladder", .name = "Diode Ladder"},
    {.word = "howl", .name = "Howl"},
    {.word = "raw", .name = "Raw"},
    {.word = "grit", .name = "Grit"},
}};

constexpr std::array<EffectSettingChoice, FilterPass::count> pass_choices{{
    {.word = "low", .name = "Low Pass"},
    {.word = "band", .name = "Band Pass"},
    {.word = "high", .name = "High Pass"},
}};

constexpr std::array<EffectSettingChoice, DiodePeak::count> diode_peak_choices{{
    {.word = "at_frequency", .name = "At Frequency"},
    {.word = "original", .name = "Original"},
}};

constexpr std::array<EffectSettingChoice, GateMode::count> gate_mode_choices{{
    {.word = "both", .name = "Both"},
    {.word = "low_pass", .name = "Low Pass"},
    {.word = "level", .name = "Level"},
}};

constexpr std::array<EffectSetting, ClassicFilterSetting::count> classic_filter_settings{{
    {.key = "character",
     .name = "Character",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(ClassicFilterCharacter::count - 1),
     .choices = character_choices},
    {.key = "type",
     .name = "Type",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(FilterPass::count - 1),
     .choices = pass_choices},
    {.key = "raw_type",
     .name = "Type",
     .type = EffectSetting::Type::list,
     .max = 1.0,
     .choices = std::span(pass_choices).first<2>()},
    {.key = "low_cut",
     .name = "Low Cut",
     .min = 20.0,
     .max = 20000.0,
     .initial = 20.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "low_cut_resonance", .name = "Low Cut Resonance", .max = 100.0, .unit = "%"},
    {.key = "frequency",
     .name = "Frequency",
     .min = 20.0,
     .max = 20000.0,
     .initial = 20000.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "resonance", .name = "Resonance", .max = 100.0, .unit = "%"},
    {.key = "peak",
     .name = "Peak",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(DiodePeak::count - 1),
     .choices = diode_peak_choices},
    {.key = "shape", .name = "Shape", .min = -100.0, .max = 100.0, .initial = -100.0, .unit = "%"},
    {.key = "band_pass", .name = "Band Pass", .type = EffectSetting::Type::flag},
    {.key = "open", .name = "Open", .max = 100.0, .initial = 100.0, .unit = "%"},
    {.key = "decay",
     .name = "Decay",
     .min = 20.0,
     .max = 5000.0,
     .initial = 250.0,
     .unit = "ms",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "mode",
     .name = "Mode",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(GateMode::count - 1),
     .choices = gate_mode_choices},
    {.key = "drive",
     .name = "Drive",
     .min = -12.0,
     .max = 36.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "bass_compensation", .name = "Bass Compensation", .max = 100.0, .unit = "%"},
    {.key = "quality",
     .name = "Quality",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(EffectQuality::count - 1),
     .initial = static_cast<double>(EffectQuality::four_times),
     .choices = quality_choices,
     .modulated = false},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 100.0, .unit = "%"},
}};

constexpr std::array<EffectSetting, DistortionSetting::count> distortion_settings{{
    {.key = "drive",
     .name = "Drive",
     .min = 0.0,
     .max = 60.0,
     .initial = 24.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "low_cut",
     .name = "Low Cut Freq",
     .min = 20.0,
     .max = 1000.0,
     .initial = 80.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "first_gain",
     .name = "Gain 1",
     .min = -24.0,
     .max = 24.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "first_curve",
     .name = "Curve 1",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(ShapeCurve::count - 1),
     .choices = curve_choices},
    {.key = "tightness",
     .name = "Tightness",
     .min = 0.0,
     .max = 100.0,
     .initial = 30.0,
     .unit = "%"},
    {.key = "second_gain",
     .name = "Gain 2",
     .min = -24.0,
     .max = 24.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "second_curve",
     .name = "Curve 2",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(ShapeCurve::count - 1),
     .initial = static_cast<double>(ShapeCurve::hard),
     .choices = curve_choices},
    {.key = "low",
     .name = "Low",
     .min = -15.0,
     .max = 15.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "middle",
     .name = "Middle",
     .min = -15.0,
     .max = 15.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "high",
     .name = "High",
     .min = -15.0,
     .max = 15.0,
     .initial = 0.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "crush", .name = "Crush", .type = EffectSetting::Type::flag},
    {.key = "bits",
     .name = "Bits",
     .min = 1.0,
     .max = 16.0,
     .initial = 8.0,
     .unit = "",
     .decimals = 1},
    {.key = "rate",
     .name = "Rate",
     .min = 200.0,
     .max = 96000.0,
     .initial = 12000.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "speaker",
     .name = "Speaker",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(DistortionSpeaker::count - 1),
     .choices = speaker_choices},
    {.key = "output",
     .name = "Output",
     .min = -24.0,
     .max = 24.0,
     .initial = -6.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "quality",
     .name = "Quality",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(EffectQuality::count - 1),
     .initial = static_cast<double>(EffectQuality::four_times),
     .choices = quality_choices,
     .modulated = false},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 100.0, .unit = "%"},
}};

constexpr std::array<EffectSettingChoice, ChorusSetting::most_voices> voice_choices{{
    {.word = "1", .name = "1"},
    {.word = "2", .name = "2"},
    {.word = "3", .name = "3"},
    {.word = "4", .name = "4"},
}};

constexpr std::array<EffectSettingChoice, PhaserSetting::most_pairs> stage_choices{{
    {.word = "2", .name = "2"},
    {.word = "4", .name = "4"},
    {.word = "6", .name = "6"},
    {.word = "8", .name = "8"},
    {.word = "10", .name = "10"},
    {.word = "12", .name = "12"},
}};

constexpr std::array<EffectSetting, ChorusSetting::count> chorus_settings{{
    {.key = "voices",
     .name = "Voices",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(ChorusSetting::most_voices - 1),
     .initial = 2.0,
     .choices = voice_choices},
    {.key = "delay",
     .name = "Delay",
     .min = 5.0,
     .max = 40.0,
     .initial = 14.0,
     .unit = "ms",
     .decimals = 1},
    {.key = "depth",
     .name = "Depth",
     .min = 0.0,
     .max = 10.0,
     .initial = 3.0,
     .unit = "ms",
     .decimals = 2},
    {.key = "feedback",
     .name = "Feedback",
     .min = -50.0,
     .max = 50.0,
     .initial = 0.0,
     .unit = "%"},
    {.key = "width",
     .name = "Width",
     .min = 0.0,
     .max = 200.0,
     .initial = 100.0,
     .unit = "%"},
    {.key = "low_dry",
     .name = "Low Dry",
     .min = 20.0,
     .max = 1000.0,
     .initial = 150.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    lfo_waveform_setting,
    lfo_synced_setting,
    lfo_cycle_setting,
    lfo_rate_setting,
    {.key = "lfo_phase",
     .name = "Stereo Phase",
     .max = 360.0,
     .initial = 90.0,
     .unit = "\u00b0"},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 50.0, .unit = "%"},
}};

constexpr std::array<EffectSetting, PhaserSetting::count> phaser_settings{{
    {.key = "stages",
     .name = "Stages",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(PhaserSetting::most_pairs - 1),
     .initial = 1.0,
     .choices = stage_choices},
    {.key = "frequency",
     .name = "Frequency",
     .min = 50.0,
     .max = 10000.0,
     .initial = 640.0,
     .unit = "Hz",
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "depth",
     .name = "Depth",
     .min = 0.0,
     .max = 4.0,
     .initial = 2.0,
     .unit = "oct",
     .decimals = 2},
    {.key = "follow",
     .name = "Follow Input",
     .min = -100.0,
     .max = 100.0,
     .initial = 0.0,
     .unit = "%"},
    {.key = "feedback",
     .name = "Feedback",
     .min = -95.0,
     .max = 95.0,
     .initial = 0.0,
     .unit = "%"},
    lfo_waveform_setting,
    lfo_synced_setting,
    lfo_cycle_setting,
    lfo_rate_setting,
    {.key = "lfo_phase",
     .name = "Stereo Phase",
     .max = 360.0,
     .initial = 90.0,
     .unit = "\u00b0"},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 50.0, .unit = "%"},
}};

constexpr std::array<EffectSetting, FlangerSetting::count> flanger_settings{{
    {.key = "delay",
     .name = "Delay",
     .min = 0.05,
     .max = 20.0,
     .initial = 1.2,
     .unit = "ms",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "depth",
     .name = "Depth",
     .min = 0.0,
     .max = 10.0,
     .initial = 0.8,
     .unit = "ms",
     .decimals = 2,
     .curve = EffectSetting::Curve::cubic},
    {.key = "feedback",
     .name = "Feedback",
     .min = -98.0,
     .max = 98.0,
     .initial = 0.0,
     .unit = "%"},
    {.key = "through_zero",
     .name = "Through Zero",
     .type = EffectSetting::Type::flag,
     .modulated = false},
    lfo_waveform_setting,
    lfo_synced_setting,
    lfo_cycle_setting,
    lfo_rate_setting,
    {.key = "lfo_phase",
     .name = "Stereo Phase",
     .max = 360.0,
     .initial = 90.0,
     .unit = "\u00b0"},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 50.0, .unit = "%"},
}};

constexpr std::array<EffectSetting, HardwareInstrumentSetting::count> hardware_instrument_settings{{
    {.key = "gain",
     .name = "Gain",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 24.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "time",
     .name = "Time",
     .min = -20.0,
     .max = 100.0,
     .unit = "ms",
     .decimals = 1,
     .modulated = false},
}};

constexpr std::array<EffectSetting, HardwareEffectSetting::count> hardware_effect_settings{{
    {.key = "send",
     .name = "Send",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 24.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "return",
     .name = "Return",
     .type = EffectSetting::Type::decibels,
     .min = silence_db,
     .max = 24.0,
     .unit = "dB",
     .decimals = 1},
    {.key = "mix", .name = "Mix", .max = 100.0, .initial = 100.0, .unit = "%"},
    {.key = "time",
     .name = "Time",
     .min = -20.0,
     .max = 100.0,
     .unit = "ms",
     .decimals = 1,
     .modulated = false},
}};

// In the order of EffectKind.
constexpr std::array<EffectType, 23> types{{
    {.kind = EffectKind::utility,
     .key = "utility",
     .name = "Utility",
     .settings = utility_settings},
    {.kind = EffectKind::eq,
     .key = "eq",
     .name = "EQ",
     .settings = eq_settings},
    {.kind = EffectKind::parametric_eq,
     .key = "parametric_eq",
     .name = "Parametric EQ",
     .settings = parametric_eq_settings},
    {.kind = EffectKind::delay,
     .key = "delay",
     .name = "Delay",
     .settings = delay_settings,
     .rings_out = true,
     .mix_off_return = 30.0},
    {.kind = EffectKind::filter,
     .key = "filter",
     .name = "Filter",
     .settings = filter_settings,
     .sidechain = true},
    {.kind = EffectKind::compressor,
     .key = "compressor",
     .name = "Compressor",
     .settings = compressor_settings,
     .sidechain = true},
    {.kind = EffectKind::limiter,
     .key = "limiter",
     .name = "Limiter",
     .settings = limiter_settings},
    {.kind = EffectKind::gate,
     .key = "gate",
     .name = "Gate",
     .settings = gate_settings,
     .sidechain = true},
    {.kind = EffectKind::saturator,
     .key = "saturator",
     .name = "Saturator",
     .settings = saturator_settings},
    {.kind = EffectKind::distortion,
     .key = "distortion",
     .name = "Distortion",
     .settings = distortion_settings},
    {.kind = EffectKind::chorus, .key = "chorus", .name = "Chorus", .settings = chorus_settings},
    {.kind = EffectKind::phaser, .key = "phaser", .name = "Phaser", .settings = phaser_settings},
    {.kind = EffectKind::flanger, .key = "flanger", .name = "Flanger", .settings = flanger_settings},
    {.kind = EffectKind::classic_filter,
     .key = "classic_filter",
     .name = "Classic Filter",
     .settings = classic_filter_settings},
    {.kind = EffectKind::reverb,
     .key = "reverb",
     .name = "Reverb",
     .settings = reverb_settings,
     .rings_out = true,
     .mix_off_return = 30.0},
    {.kind = EffectKind::hardware_instrument,
     .key = "hardware_instrument",
     .name = "Hardware Instrument",
     .settings = hardware_instrument_settings,
     .hardware = true,
     .instrument = true},
    {.kind = EffectKind::hardware_effect,
     .key = "hardware_effect",
     .name = "Hardware Effect",
     .settings = hardware_effect_settings,
     .hardware = true},
    {.kind = EffectKind::note_length,
     .key = "note_length",
     .name = "Note length",
     .settings = note_length_settings,
     .notes = true},
    {.kind = EffectKind::arpeggiator,
     .key = "arpeggiator",
     .name = "Arpeggiator",
     .settings = arpeggiator_settings,
     .notes = true},
    {.kind = EffectKind::chord,
     .key = "chord",
     .name = "Chord",
     .settings = chord_settings,
     .notes = true},
    {.kind = EffectKind::scale,
     .key = "scale",
     .name = "Scale",
     .settings = scale_settings,
     .notes = true},
    {.kind = EffectKind::random,
     .key = "random",
     .name = "Random",
     .settings = random_settings,
     .notes = true},
    {.kind = EffectKind::velocity,
     .key = "velocity",
     .name = "Velocity",
     .settings = velocity_settings,
     .notes = true},
}};

std::string shown(double value)
{
    return json::Value::number(value).text();
}

std::string must_be(std::string_view key)
{
    return "\"" + std::string(key) + "\" must be ";
}

} // namespace

bool classic_filter_has(std::size_t character, std::size_t setting) noexcept
{
    using C = ClassicFilterCharacter;
    using S = ClassicFilterSetting;
    switch (setting) {
    case S::type: return character == C::howl || character == C::grit;
    case S::raw_type: return character == C::raw;
    case S::peak: return character == C::diode_ladder;
    case S::low_cut:
    case S::low_cut_resonance: return character == C::twin;
    case S::frequency:
    case S::resonance: return character != C::low_pass_gate;
    case S::shape:
    case S::band_pass: return character == C::sweep;
    case S::open:
    case S::decay:
    case S::mode: return character == C::low_pass_gate;
    case S::bass_compensation:
        return character == C::ladder || character == C::four_stage || character == C::diode_ladder;
    default: return true;
    }
}

Scale scale_of(std::span<const double> settings) noexcept
{
    const auto whole = [&settings](std::size_t setting) {
        return static_cast<std::size_t>(std::lround(std::max(0.0, settings[setting])));
    };
    Scale scale{.root = static_cast<std::uint8_t>(
                    std::min<std::size_t>(whole(EffectScaleSetting::root), Scale::pitches - 1))};
    if (const std::size_t name = whole(EffectScaleSetting::name); name < scale_table.size()) {
        scale.steps = scale_table[name].steps;
        return scale;
    }
    unsigned steps = 0;
    for (std::size_t n = 0; n < Scale::pitches; ++n) {
        steps |= settings[EffectScaleSetting::own + n] >= 0.5 ? 1U << n : 0U;
    }
    scale.steps = steps != 0 ? static_cast<std::uint16_t>(steps) : Scale::all_steps;
    return scale;
}

DestinationRange EffectSetting::range() const noexcept
{
    switch (type) {
    case Type::decibels:
        return {.min = 0.0,
                .max = db_to_gain(max),
                .curve = DestinationRange::Curve::volume,
                .smoothed = true};
    case Type::flag:
        return DestinationRange::stepped(0.0, 1.0, 2);
    case Type::list:
        return DestinationRange::stepped(0.0, max, choices.size());
    case Type::number:
        switch (curve) {
        case Curve::linear: return {.min = min, .max = max, .volts = volts};
        case Curve::logarithmic:
            return {.min = min,
                    .max = max,
                    .curve = DestinationRange::Curve::logarithmic,
                    .pitched = unit == "Hz"};
        case Curve::cubic:
            return {.min = min, .max = max, .curve = DestinationRange::Curve::cubic};
        case Curve::centred_cubic:
            return {.min = min, .max = max, .curve = DestinationRange::Curve::centred_cubic};
        }
        break;
    }
    return {.min = min, .max = max};
}

double EffectSetting::base_of(double value) const noexcept
{
    return type == Type::decibels ? db_to_gain(value) : value;
}

std::optional<std::string> EffectSetting::range_end_refusal(double value) const
{
    // Each is written so that it refuses a NaN too.
    if (type == Type::decibels) {
        return value <= max ? std::nullopt
                            : std::optional(must_be(key) + "at most " + shown(max) + " dB");
    }
    return value >= min && value <= max
               ? std::nullopt
               : std::optional(must_be(key) + "from " + shown(min) + " to " + shown(max));
}

std::optional<std::string> EffectSetting::refusal(double value) const
{
    if (auto refused = range_end_refusal(value)) {
        return refused;
    }
    if ((type == Type::flag || type == Type::list) && value != std::floor(value)) {
        return must_be(key) + "a whole number";
    }
    return std::nullopt;
}

std::optional<std::size_t> EffectType::setting(std::string_view wanted) const noexcept
{
    const auto found = std::ranges::find(settings, wanted, &EffectSetting::key);
    return found == settings.end()
               ? std::nullopt
               : std::optional(static_cast<std::size_t>(found - settings.begin()));
}

std::vector<double> EffectType::initial(bool on_return) const
{
    std::vector<double> values;
    values.reserve(settings.size());
    for (const EffectSetting& setting : settings) {
        values.push_back(setting.initial);
    }
    if (!on_return && mix_off_return) {
        if (const auto mix = setting("mix")) {
            values[*mix] = *mix_off_return;
        }
    }
    return values;
}

std::span<const EffectType> effect_types() noexcept
{
    return types;
}

const EffectType& effect_type(EffectKind kind) noexcept
{
    return types[static_cast<std::size_t>(kind)];
}

} // namespace evenflow::engine
