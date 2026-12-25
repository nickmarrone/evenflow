// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/modulator.hpp>

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/destination_range.hpp>

#include "setting_limits.hpp"
#include "tool_settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, lfo_waveform_words.size()> waveform_choices{{
    {.word = "sine", .name = "Sine"},
    {.word = "triangle", .name = "Triangle"},
    {.word = "ramp_up", .name = "Ramp Up"},
    {.word = "ramp_down", .name = "Ramp Down"},
    {.word = "square", .name = "Square"},
    {.word = "random", .name = "Random"},
}};

using detail::cycle_choices;
using detail::direction_choices;

// Off, then from Lfo::min_steps to Lfo::max_steps.
constexpr std::array<EffectSettingChoice, Lfo::max_steps - Lfo::min_steps + 2> steps_choices{{
    {"off", "Off"}, {"2", "2"},   {"3", "3"},   {"4", "4"},   {"5", "5"},   {"6", "6"},
    {"7", "7"},     {"8", "8"},   {"9", "9"},   {"10", "10"}, {"11", "11"}, {"12", "12"},
    {"13", "13"},   {"14", "14"}, {"15", "15"}, {"16", "16"}, {"17", "17"}, {"18", "18"},
    {"19", "19"},   {"20", "20"}, {"21", "21"}, {"22", "22"}, {"23", "23"}, {"24", "24"},
}};

constexpr double last_of(std::size_t count) noexcept
{
    return static_cast<double>(count - 1);
}

// What starts a Modulator (TOOL-47): an input in volts.
constexpr EffectSetting gate_input{
    .key = "gate", .name = "Gate", .max = cv_gate_volts, .unit = "V", .decimals = 1, .volts = true,
    .gate = true};

constexpr std::array<EffectSetting, LfoSetting::count> lfo_settings{{
    {.key = "level", .name = "Level", .max = 1.0, .initial = 1.0, .decimals = 2, .share = true},
    {.key = "bias", .name = "Bias", .min = -1.0, .max = 1.0, .decimals = 2, .share = true},
    {.key = "waveform",
     .name = "Waveform",
     .type = EffectSetting::Type::list,
     .max = last_of(waveform_choices.size()),
     .choices = waveform_choices},
    {.key = "rate_hz",
     .name = "Rate",
     .min = Lfo::min_rate_hz,
     .max = Lfo::times_ten_factor * Lfo::max_rate_hz,
     .initial = Lfo::default_rate_hz,
     .unit = "Hz",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "synced", .name = "Sync", .type = EffectSetting::Type::flag},
    {.key = "cycle",
     .name = "Cycle",
     .type = EffectSetting::Type::list,
     .max = last_of(cycle_choices.size()),
     .initial = 18.0, // 1 bar
     .choices = cycle_choices},
    {.key = "phase_degrees", .name = "Phase", .max = 360.0, .unit = "\xc2\xb0"},
    {.key = "shape",
     .name = "Shape",
     .min = -Lfo::max_shape,
     .max = Lfo::max_shape,
     .decimals = 2,
     .share = true},
    {.key = "steps",
     .name = "Steps",
     .type = EffectSetting::Type::list,
     .max = last_of(steps_choices.size()),
     .choices = steps_choices},
    {.key = "jitter", .name = "Jitter", .max = 1.0, .decimals = 2, .share = true},
    {.key = "smooth", .name = "Smooth", .max = 1.0, .decimals = 2, .share = true},
    {.key = "hold", .name = "Hold", .type = EffectSetting::Type::flag},
    gate_input,
}};

constexpr std::array<EffectSetting, 2> clip_modulation_settings{
    {lfo_settings[ModulatorSetting::level], lfo_settings[ModulatorSetting::bias]}};

constexpr std::array<EffectSettingChoice, envelope_mode_words.size()> mode_choices{{
    {.word = "ad", .name = "AD"},
    {.word = "ar", .name = "AR"},
    {.word = "asr", .name = "ASR"},
    {.word = "adsr", .name = "ADSR"},
    {.word = "dahdsr", .name = "DAHDSR"},
}};

// One of the five times (ENV-2): fine at the bottom, where most are.
constexpr EffectSetting envelope_time(std::string_view key, std::string_view name,
                                      double initial) noexcept
{
    return {.key = key,
            .name = name,
            .max = Envelope::max_seconds,
            .initial = initial,
            .unit = "s",
            .decimals = 3,
            .curve = EffectSetting::Curve::cubic};
}

constexpr EffectSetting envelope_curve(std::string_view key, std::string_view name,
                                       double initial) noexcept
{
    return {.key = key,
            .name = name,
            .min = -Envelope::max_curve,
            .max = Envelope::max_curve,
            .initial = initial,
            .decimals = 2};
}

constexpr std::array<EffectSetting, EnvelopeSetting::count> envelope_settings{{
    lfo_settings[ModulatorSetting::level],
    lfo_settings[ModulatorSetting::bias],
    envelope_time("delay_s", "Delay", 0.0),
    envelope_time("attack_s", "Attack", 0.005),
    envelope_time("hold_s", "Hold", 0.0),
    envelope_time("decay_s", "Decay", 0.3),
    {.key = "sustain", .name = "Sustain", .max = 1.0, .initial = 0.7, .decimals = 2, .share = true},
    envelope_time("release_s", "Release", 0.2),
    envelope_curve("attack_curve", "Attack Curve", 0.0),
    envelope_curve("decay_curve", "Decay Curve", 0.5),
    envelope_curve("release_curve", "Release Curve", 0.5),
    {.key = "mode",
     .name = "Mode",
     .type = EffectSetting::Type::list,
     .max = last_of(mode_choices.size()),
     .initial = 3.0, // ADSR
     .choices = mode_choices},
    {.key = "loop", .name = "Loop", .type = EffectSetting::Type::flag},
    {.key = "from_zero", .name = "From Zero", .type = EffectSetting::Type::flag},
    {.key = "velocity", .name = "Velocity", .max = 1.0, .decimals = 2, .share = true},
    {.key = "legato", .name = "Legato", .type = EffectSetting::Type::flag},
    gate_input,
    {.key = "gate_velocity",
     .name = "Gate Velocity",
     .max = cv_gate_volts,
     .unit = "V",
     .decimals = 1,
     .volts = true},
}};

constexpr std::array<EffectSetting, StepSequencerSetting::count> step_sequencer_settings{{
    lfo_settings[ModulatorSetting::level],
    lfo_settings[ModulatorSetting::bias],
    {.key = "rate_hz",
     .name = "Rate",
     .min = StepSequencer::min_rate_hz,
     .max = StepSequencer::max_rate_hz,
     .initial = StepSequencer::default_rate_hz,
     .unit = "Hz",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "synced", .name = "Sync", .type = EffectSetting::Type::flag, .initial = 1.0},
    {.key = "length",
     .name = "Length",
     .type = EffectSetting::Type::list,
     .max = last_of(cycle_choices.size()),
     .initial = 7.0, // 1/16
     .choices = cycle_choices},
    {.key = "direction",
     .name = "Direction",
     .type = EffectSetting::Type::list,
     .max = last_of(direction_choices.size()),
     .choices = direction_choices},
    {.key = "glide", .name = "Glide", .max = 1.0, .decimals = 2, .share = true},
    {.key = "randomness", .name = "Randomness", .max = 1.0, .decimals = 2, .share = true},
    {.key = "gate_length",
     .name = "Gate Length",
     .max = StepSequencer::max_gate_length,
     .initial = 1.0,
     .decimals = 2,
     .share = true},
    {.key = "trigger_s",
     .name = "Trigger",
     .min = StepSequencer::min_trigger,
     .max = StepSequencer::max_trigger,
     .initial = 0.005,
     .unit = "s",
     .decimals = 3},
    {.key = "semitones", .name = "Semitones", .type = EffectSetting::Type::flag},
    gate_input,
}};

constexpr std::array<EffectSettingChoice, follower_detect_words.size()> detect_choices{{
    {.word = "peak", .name = "Peak"},
    {.word = "rms", .name = "RMS"},
}};

constexpr std::array<EffectSettingChoice, follower_scale_words.size()> scale_choices{{
    {.word = "linear", .name = "Linear"},
    {.word = "decibels", .name = "Decibels"},
}};

constexpr auto delay_choices = [] {
    std::array<EffectSettingChoice, follower_delay_words.size()> choices{};
    for (std::size_t n = 0; n < choices.size(); ++n) {
        choices[n] = cycle_choices[n];
    }
    return choices;
}();

constexpr EffectSetting cut_frequency(std::string_view key, std::string_view name,
                                      double initial) noexcept
{
    return {.key = key,
            .name = name,
            .min = Follower::min_cut_hz,
            .max = Follower::max_cut_hz,
            .initial = initial,
            .unit = "Hz",
            .curve = EffectSetting::Curve::logarithmic};
}

constexpr EffectSetting follower_level(std::string_view key, std::string_view name,
                                       double initial) noexcept
{
    return {.key = key,
            .name = name,
            .min = Follower::min_level_db,
            .max = Follower::max_level_db,
            .initial = initial,
            .unit = "dB",
            .decimals = 1};
}

constexpr EffectSetting follower_time(std::string_view key, std::string_view name,
                                      double initial) noexcept
{
    EffectSetting setting = envelope_time(key, name, initial);
    setting.max = Follower::max_time_s;
    return setting;
}

constexpr std::array<EffectSetting, FollowerSetting::count> follower_settings{{
    lfo_settings[ModulatorSetting::level],
    lfo_settings[ModulatorSetting::bias],
    {.key = "gain_db",
     .name = "Gain",
     .min = Follower::min_gain_db,
     .max = Follower::max_gain_db,
     .unit = "dB",
     .decimals = 1},
    {.key = "low_cut", .name = "Low Cut", .type = EffectSetting::Type::flag},
    cut_frequency("low_cut_hz", "Low Cut Frequency", Follower{}.low_cut_hz),
    {.key = "high_cut", .name = "High Cut", .type = EffectSetting::Type::flag},
    cut_frequency("high_cut_hz", "High Cut Frequency", Follower{}.high_cut_hz),
    {.key = "detect",
     .name = "Detect",
     .type = EffectSetting::Type::list,
     .max = last_of(detect_choices.size()),
     .choices = detect_choices},
    follower_time("rise_s", "Rise", Follower{}.rise_s),
    follower_time("fall_s", "Fall", Follower{}.fall_s),
    {.key = "scale",
     .name = "Scale",
     .type = EffectSetting::Type::list,
     .max = last_of(scale_choices.size()),
     .choices = scale_choices},
    follower_level("floor_db", "Floor", Follower{}.floor_db),
    follower_level("ceiling_db", "Ceiling", Follower{}.ceiling_db),
    {.key = "delay_synced", .name = "Delay Sync", .type = EffectSetting::Type::flag},
    {.key = "delay_s",
     .name = "Delay",
     .max = Follower::max_delay_s,
     .unit = "s",
     .decimals = 3,
     .curve = EffectSetting::Curve::cubic},
    {.key = "delay_note",
     .name = "Delay Note",
     .type = EffectSetting::Type::list,
     .max = last_of(delay_choices.size()),
     .initial = 7.0, // 1/16
     .choices = delay_choices},
}};

constexpr std::array<EffectSettingChoice, random_algorithm_words.size()> algorithm_choices{{
    {.word = "drift", .name = "Drift"},
    {.word = "wander", .name = "Wander"},
    {.word = "turbulence", .name = "Turbulence"},
    {.word = "hold", .name = "Hold"},
    {.word = "bell", .name = "Bell"},
    {.word = "shuffle", .name = "Shuffle"},
    {.word = "loop", .name = "Loop"},
    {.word = "bursts", .name = "Bursts"},
    {.word = "chaos", .name = "Chaos"},
}};

constexpr std::array<EffectSetting, RandomSetting::count> random_settings{{
    lfo_settings[ModulatorSetting::level],
    lfo_settings[ModulatorSetting::bias],
    {.key = "algorithm",
     .name = "Algorithm",
     .type = EffectSetting::Type::list,
     .max = last_of(algorithm_choices.size()),
     .choices = algorithm_choices},
    {.key = "rate_hz",
     .name = "Rate",
     .min = RandomModulator::min_rate_hz,
     .max = RandomModulator::max_rate_hz,
     .initial = RandomModulator::default_rate_hz,
     .unit = "Hz",
     .decimals = 2,
     .curve = EffectSetting::Curve::logarithmic},
    {.key = "synced", .name = "Sync", .type = EffectSetting::Type::flag, .initial = 1.0},
    {.key = "length",
     .name = "Length",
     .type = EffectSetting::Type::list,
     .max = last_of(cycle_choices.size()),
     .initial = 16.0, // 1/2
     .choices = cycle_choices},
    {.key = "glide", .name = "Glide", .max = 1.0, .decimals = 2, .share = true},
    {.key = "step_size",
     .name = "Step Size",
     .min = RandomModulator::min_step_size,
     .max = 1.0,
     .initial = RandomModulator::default_step_size,
     .decimals = 2},
    {.key = "values",
     .name = "Values",
     .min = 1.0,
     .max = static_cast<double>(RandomModulator::max_values),
     .initial = 8.0,
     .decimals = 0},
    {.key = "change", .name = "Change", .max = 1.0, .decimals = 2, .share = true},
    {.key = "density",
     .name = "Density",
     .max = 1.0,
     .initial = 0.25,
     .decimals = 2,
     .share = true},
    gate_input,
}};

std::size_t nearest(double value, std::size_t count) noexcept EVENFLOW_REALTIME
{
    // A NaN is the first.
    const double place = std::round(value);
    return place > 0.0 ? std::min(static_cast<std::size_t>(place), count - 1) : 0;
}

double within(double value, double least, double most) noexcept EVENFLOW_REALTIME
{
    return value > least ? std::min(value, most) : least; // a NaN is the least
}

} // namespace

namespace {

struct KindWords {
    const char* word;
    const char* name;
    const char* stem;
    char letter;
};
// In the order of ModulatorKind.
constexpr std::array<KindWords, std::variant_size_v<ModulatorKind>> kind_words{{
    {"lfo", "LFO", "LFO", 'L'},
    {"envelope", "Envelope", "ENV", 'E'},
    {"step_sequencer", "Sequencer", "SEQ", 'Q'},
    {"follower", "Follower", "FOL", 'F'},
    {"random", "Random", "RND", 'R'},
    {"clip_modulation", "Clip Modulation", "Clip Modulation", 'C'},
    {"attenuverter", "Attenuverter", "ATT", 'A'},
    {"notes_to_cv", "Notes to CV", "NCV", 'K'}, // for keys
    {"vca", "VCA", "VCA", 'V'},
    {"rectifier", "Rectifier", "REC", 'W'}, // for wave
    {"logic", "Logic", "LOG", 'G'},
    {"compare", "Compare", "CMP", 'P'},
    {"div_mult", "Div / Mult", "DIV", 'D'},
    {"bernoulli_gate", "Bernoulli Gate", "BRN", 'B'},
    {"noise", "Noise", "NOI", 'Z'},   // for the hiss
    {"hold", "Hold", "HLD", 'H'},
    {"slew", "Slew", "SLW", 'S'},
    {"quantizer", "Quantizer", "QNT", 'U'}, // for tune
    {"keyframes", "Keyframes", "KEY", 'Y'},
    {"segments", "Segments", "SEG", 'I'}, // for its pieces
    {"gate_sequencer", "Gate Sequencer", "GSQ", 'T'}, // for triggers
    {"hardware_cv_in", "Hardware CV In", "CVI", 'J'}, // for its jack
    {"hardware_cv_out", "Hardware CV Out", "CVO", 'O'},
}};

const KindWords& words_of(const ModulatorKind& kind) noexcept
{
    return kind_words[kind.index()];
}

} // namespace

const char* modulator_kind_word(const ModulatorKind& kind) noexcept
{
    return words_of(kind).word;
}

std::optional<ModulatorKind> modulator_kind_for(std::string_view word)
{
    const auto found = std::ranges::find(kind_words, word, &KindWords::word);
    if (found == kind_words.end()) {
        return std::nullopt;
    }
    return [place = static_cast<std::size_t>(found - kind_words.begin())]<std::size_t... n>(
               std::index_sequence<n...>) {
        std::optional<ModulatorKind> kind;
        ((n == place ? static_cast<void>(kind.emplace(std::in_place_index<n>)) : void()), ...);
        return kind;
    }(std::make_index_sequence<kind_words.size()>{});
}

std::string modulator_kind_words()
{
    std::string all;
    for (std::size_t n = 0; n < kind_words.size(); ++n) {
        all += n == 0 ? "" : n + 1 == kind_words.size() ? " or " : ", ";
        all += "\"" + std::string(kind_words[n].word) + "\"";
    }
    return all;
}

char modulator_letter(const ModulatorKind& kind) noexcept
{
    return words_of(kind).letter;
}

const char* modulator_kind_name(const ModulatorKind& kind) noexcept
{
    return words_of(kind).name;
}

std::string modulator_stem(const ModulatorKind& kind, bool projects)
{
    return (projects ? "Project " : "") + std::string(words_of(kind).stem) + " ";
}

bool is_named_by_tag(const Modulator& modulator)
{
    const std::string number = std::to_string(modulator.tag);
    return modulator.name == modulator_stem(modulator.kind, false) + number
           || modulator.name == modulator_stem(modulator.kind, true) + number;
}

void check_settings(const Modulator& modulator)
{
    const auto limits = detail::project_limits();
    Modulator::describe(modulator, limits);
    if (modulator.name.empty()) {
        throw std::invalid_argument("Project: a Modulator has a name");
    }
    std::visit([](const auto& kind) { check_settings(kind); }, modulator.kind);
}

template <>
std::span<const EffectSetting> settings_of_kind<Lfo>() noexcept EVENFLOW_REALTIME
{
    return lfo_settings;
}

template <>
std::span<const EffectSetting> settings_of_kind<Envelope>() noexcept EVENFLOW_REALTIME
{
    return envelope_settings;
}

template <>
std::span<const EffectSetting> settings_of_kind<StepSequencer>() noexcept EVENFLOW_REALTIME
{
    return step_sequencer_settings;
}

template <>
std::span<const EffectSetting> settings_of_kind<RandomModulator>() noexcept EVENFLOW_REALTIME
{
    return random_settings;
}

template <>
std::span<const EffectSetting> settings_of_kind<Follower>() noexcept EVENFLOW_REALTIME
{
    return follower_settings;
}

namespace {

// What `of` says of a CV tool, or `otherwise`.
template <typename Value, typename Of>
[[nodiscard]] Value of_tool(const ModulatorKind& kind, Value otherwise, const Of& of)
{
    return std::visit(
        [&]<typename Kind>(const Kind& tool) -> Value {
            if constexpr (CvTool<Kind>) {
                return of(tool);
            } else {
                return otherwise;
            }
        },
        kind);
}

} // namespace

std::size_t output_count(const ModulatorKind& kind) noexcept
{
    const std::size_t own =
        std::holds_alternative<StepSequencer>(kind) ? StepSequencer::outputs
        : has_slopes(kind)                          ? SlopeOutput::count
                                                    : 1;
    return of_tool<std::size_t>(kind, own, [](const auto& tool) { return tool.output_count(); });
}

std::optional<std::size_t> moved_setting(const ModulatorKind& from, const ModulatorKind& to,
                                         std::size_t setting)
{
    const auto* const was = std::get_if<Segments>(&from);
    const auto* const now = std::get_if<Segments>(&to);
    return was != nullptr && now != nullptr ? was->moved_setting(*now, setting)
                                            : std::optional(setting);
}

std::optional<std::size_t> moved_output(const ModulatorKind& from, const ModulatorKind& to,
                                        std::size_t output)
{
    const auto* const was = std::get_if<Segments>(&from);
    const auto* const now = std::get_if<Segments>(&to);
    return was != nullptr && now != nullptr ? was->moved_output(*now, output)
                                            : std::optional(output);
}

std::string module_output_name(const ModulatorKind& kind, std::size_t output)
{
    // Its values are the module itself.
    const bool gates =
        std::holds_alternative<StepSequencer>(kind) && output == StepSequencer::gate_output;
    const char* const own = has_slopes(kind) ? SlopeOutput::name(output) : gates ? "Gate" : "";
    return of_tool<std::string>(kind, own,
                                [output](const auto& tool) { return tool.output_name(output); });
}

std::span<const EffectSetting> modulator_settings(const ModulatorKind& kind) noexcept
{
    if (!has_level_and_bias(kind)) {
        return of_tool<std::span<const EffectSetting>>(
            kind, {}, [](const auto& tool) { return tool.settings(); });
    }
    if (std::holds_alternative<Envelope>(kind)) {
        return envelope_settings;
    }
    if (std::holds_alternative<StepSequencer>(kind)) {
        return step_sequencer_settings;
    }
    if (std::holds_alternative<Follower>(kind)) {
        return follower_settings;
    }
    if (std::holds_alternative<RandomModulator>(kind)) {
        return random_settings;
    }
    if (std::holds_alternative<ClipModulation>(kind)) {
        return clip_modulation_settings;
    }
    return lfo_settings;
}

bool is_gate_output(const ModulatorKind& kind, std::size_t output) noexcept
{
    return std::visit(
        [output]<typename Kind>(const Kind& settings) {
            if constexpr (std::is_same_v<Kind, StepSequencer>) {
                return output == StepSequencer::gate_output;
            } else if constexpr (std::is_same_v<Kind, NotesToCv>) {
                return output == NotesToCv::gate;
            } else if constexpr (std::is_same_v<Kind, Quantizer>) {
                return output == Quantizer::gate_out;
            } else if constexpr (std::is_same_v<Kind, HardwareCvIn>) {
                return output == HardwareCvIn::gate;
            } else if constexpr (std::is_same_v<Kind, GateSequencer>) {
                return output % GateSequencer::of_a_row == GateSequencer::gate;
            } else if constexpr (std::is_same_v<Kind, Segments>) {
                return output != Segments::curve;
            } else if constexpr (std::is_same_v<Kind, Lfo> || std::is_same_v<Kind, Envelope>) {
                return output != SlopeOutput::value;
            } else if constexpr (std::is_same_v<Kind, Keyframes>) {
                return output == settings.gate();
            } else if constexpr (std::is_same_v<Kind, Logic>) {
                return settings.puts_out == LogicOutput::gates;
            } else {
                return std::is_same_v<Kind, Compare> || std::is_same_v<Kind, DivMult>
                       || std::is_same_v<Kind, BernoulliGate>;
            }
        },
        kind);
}

std::optional<std::size_t> gate_setting(const ModulatorKind& kind) noexcept
{
    if (std::holds_alternative<Lfo>(kind)) {
        return LfoSetting::gate;
    }
    if (std::holds_alternative<Envelope>(kind)) {
        return EnvelopeSetting::gate;
    }
    if (std::holds_alternative<StepSequencer>(kind)) {
        return StepSequencerSetting::gate;
    }
    if (std::holds_alternative<RandomModulator>(kind)) {
        return RandomSetting::gate;
    }
    return std::visit(
        []<typename Kind>(const Kind&) -> std::optional<std::size_t> {
            if constexpr (StartedCvTool<Kind>) {
                return Kind::started_by();
            } else {
                return std::nullopt;
            }
        },
        kind);
}

std::optional<std::size_t> gate_velocity_setting(const ModulatorKind& kind) noexcept
{
    return std::holds_alternative<Envelope>(kind) ? std::optional(EnvelopeSetting::gate_velocity)
                                                  : std::nullopt;
}

double modulator_setting(const Modulator& modulator, std::size_t setting) noexcept
{
    if (!has_level_and_bias(modulator.kind)) {
        return of_tool<double>(modulator.kind, 0.0, [setting](const auto& tool) {
            return setting_of(tool, setting);
        });
    }
    if (setting == gate_setting(modulator.kind)
        || setting == gate_velocity_setting(modulator.kind)) {
        return 0.0; // what is patched there
    }
    if (setting == ModulatorSetting::level) {
        return modulator.level;
    }
    if (setting == ModulatorSetting::bias) {
        return modulator.bias;
    }
    if (const Envelope* const envelope = modulator.envelope()) {
        switch (setting) {
        case EnvelopeSetting::delay: return envelope->delay_s;
        case EnvelopeSetting::attack: return envelope->attack_s;
        case EnvelopeSetting::hold: return envelope->hold_s;
        case EnvelopeSetting::decay: return envelope->decay_s;
        case EnvelopeSetting::sustain: return envelope->sustain;
        case EnvelopeSetting::release: return envelope->release_s;
        case EnvelopeSetting::attack_curve: return envelope->attack_curve;
        case EnvelopeSetting::decay_curve: return envelope->decay_curve;
        case EnvelopeSetting::release_curve: return envelope->release_curve;
        case EnvelopeSetting::mode: return static_cast<double>(envelope->mode);
        case EnvelopeSetting::loop: return envelope->loop ? 1.0 : 0.0;
        case EnvelopeSetting::from_zero: return envelope->from_zero ? 1.0 : 0.0;
        case EnvelopeSetting::velocity: return envelope->velocity;
        case EnvelopeSetting::legato: return envelope->legato ? 1.0 : 0.0;
        default: return 0.0;
        }
    }
    const auto place_of = [](const auto& words, const auto& value) {
        std::size_t place = 0;
        while (place + 1 < words.size() && !(words[place].value == value)) {
            ++place;
        }
        return static_cast<double>(place);
    };
    if (const Follower* const follower = modulator.follower()) {
        const auto flag = [](bool on) { return on ? 1.0 : 0.0; };
        switch (setting) {
        case FollowerSetting::gain: return follower->gain_db;
        case FollowerSetting::low_cut: return flag(follower->low_cut);
        case FollowerSetting::low_cut_hz: return follower->low_cut_hz;
        case FollowerSetting::high_cut: return flag(follower->high_cut);
        case FollowerSetting::high_cut_hz: return follower->high_cut_hz;
        case FollowerSetting::detect: return place_of(follower_detect_words, follower->detect);
        case FollowerSetting::rise: return follower->rise_s;
        case FollowerSetting::fall: return follower->fall_s;
        case FollowerSetting::scale: return place_of(follower_scale_words, follower->scale);
        case FollowerSetting::floor: return follower->floor_db;
        case FollowerSetting::ceiling: return follower->ceiling_db;
        case FollowerSetting::delay_synced: return flag(follower->delay_synced);
        case FollowerSetting::delay: return follower->delay_s;
        case FollowerSetting::delay_note:
            return place_of(follower_delay_words, follower->delay_note);
        default: return 0.0;
        }
    }
    if (const StepSequencer* const sequencer = modulator.step_sequencer()) {
        switch (setting) {
        case StepSequencerSetting::rate: return sequencer->rate_hz;
        case StepSequencerSetting::synced: return sequencer->synced ? 1.0 : 0.0;
        case StepSequencerSetting::length: return place_of(lfo_cycle_words, sequencer->length);
        case StepSequencerSetting::direction:
            return place_of(step_direction_words, sequencer->direction);
        case StepSequencerSetting::glide: return sequencer->glide;
        case StepSequencerSetting::randomness: return sequencer->randomness;
        case StepSequencerSetting::gate_length: return sequencer->gate_length;
        case StepSequencerSetting::trigger: return sequencer->trigger_s;
        case StepSequencerSetting::semitones: return sequencer->semitones ? 1.0 : 0.0;
        default: return 0.0;
        }
    }
    if (const RandomModulator* const random = modulator.random()) {
        switch (setting) {
        case RandomSetting::algorithm: return place_of(random_algorithm_words, random->algorithm);
        case RandomSetting::rate: return random->rate_hz;
        case RandomSetting::synced: return random->synced ? 1.0 : 0.0;
        case RandomSetting::length: return place_of(lfo_cycle_words, random->length);
        case RandomSetting::glide: return random->glide;
        case RandomSetting::step_size: return random->step_size;
        case RandomSetting::values: return random->values;
        case RandomSetting::change: return random->change;
        case RandomSetting::density: return random->density;
        default: return 0.0;
        }
    }
    const Lfo* const found = modulator.lfo();
    if (found == nullptr) {
        return 0.0;
    }
    const Lfo& lfo = *found;
    switch (setting) {
    case LfoSetting::waveform: return place_of(lfo_waveform_words, lfo.waveform);
    case LfoSetting::rate: return lfo.rate_hz;
    case LfoSetting::synced: return lfo.synced ? 1.0 : 0.0;
    case LfoSetting::cycle: return place_of(lfo_cycle_words, lfo.cycle);
    case LfoSetting::phase: return lfo.phase_degrees;
    case LfoSetting::shape: return lfo.shape;
    case LfoSetting::steps:
        return lfo.steps < Lfo::min_steps ? 0.0 : static_cast<double>(lfo.steps - 1);
    case LfoSetting::jitter: return lfo.jitter;
    case LfoSetting::smooth: return lfo.smooth;
    case LfoSetting::hold: return lfo.hold ? 1.0 : 0.0;
    default: return 0.0;
    }
}

void set_modulator_setting(Lfo& lfo, std::size_t setting, double value) noexcept EVENFLOW_REALTIME
{
    switch (setting) {
    case LfoSetting::waveform:
        lfo.waveform = lfo_waveform_words[nearest(value, lfo_waveform_words.size())].value;
        break;
    case LfoSetting::rate:
        lfo.rate_hz = within(value, Lfo::min_rate_hz, Lfo::times_ten_factor * Lfo::max_rate_hz);
        break;
    case LfoSetting::synced: lfo.synced = nearest(value, 2) == 1; break;
    case LfoSetting::cycle:
        lfo.cycle = lfo_cycle_words[nearest(value, lfo_cycle_words.size())].value;
        break;
    case LfoSetting::phase: lfo.phase_degrees = within(value, 0.0, 360.0); break;
    case LfoSetting::shape: lfo.shape = within(value, -Lfo::max_shape, Lfo::max_shape); break;
    case LfoSetting::steps: {
        const std::size_t place = nearest(value, steps_choices.size());
        lfo.steps = place == 0 ? 0 : static_cast<int>(place) + 1;
        break;
    }
    case LfoSetting::jitter: lfo.jitter = within(value, 0.0, 1.0); break;
    case LfoSetting::smooth: lfo.smooth = within(value, 0.0, 1.0); break;
    case LfoSetting::hold: lfo.hold = nearest(value, 2) == 1; break;
    default: break;
    }
}

void set_modulator_setting(Envelope& envelope, std::size_t setting, double value) noexcept
    EVENFLOW_REALTIME
{
    constexpr double most = Envelope::max_seconds;
    constexpr double bend = Envelope::max_curve;
    switch (setting) {
    case EnvelopeSetting::delay: envelope.delay_s = within(value, 0.0, most); break;
    case EnvelopeSetting::attack: envelope.attack_s = within(value, 0.0, most); break;
    case EnvelopeSetting::hold: envelope.hold_s = within(value, 0.0, most); break;
    case EnvelopeSetting::decay: envelope.decay_s = within(value, 0.0, most); break;
    case EnvelopeSetting::sustain: envelope.sustain = within(value, 0.0, 1.0); break;
    case EnvelopeSetting::release: envelope.release_s = within(value, 0.0, most); break;
    case EnvelopeSetting::attack_curve: envelope.attack_curve = within(value, -bend, bend); break;
    case EnvelopeSetting::decay_curve: envelope.decay_curve = within(value, -bend, bend); break;
    case EnvelopeSetting::release_curve:
        envelope.release_curve = within(value, -bend, bend);
        break;
    case EnvelopeSetting::mode:
        envelope.mode = envelope_mode_words[nearest(value, envelope_mode_words.size())].value;
        break;
    case EnvelopeSetting::loop: envelope.loop = nearest(value, 2) == 1; break;
    case EnvelopeSetting::from_zero: envelope.from_zero = nearest(value, 2) == 1; break;
    case EnvelopeSetting::velocity: envelope.velocity = within(value, 0.0, 1.0); break;
    case EnvelopeSetting::legato: envelope.legato = nearest(value, 2) == 1; break;
    default: break;
    }
}

void set_modulator_setting(StepSequencer& sequencer, std::size_t setting,
                           double value) noexcept EVENFLOW_REALTIME
{
    switch (setting) {
    case StepSequencerSetting::rate:
        sequencer.rate_hz = within(value, StepSequencer::min_rate_hz, StepSequencer::max_rate_hz);
        break;
    case StepSequencerSetting::synced: sequencer.synced = nearest(value, 2) == 1; break;
    case StepSequencerSetting::length:
        sequencer.length = lfo_cycle_words[nearest(value, lfo_cycle_words.size())].value;
        break;
    case StepSequencerSetting::direction:
        sequencer.direction =
            step_direction_words[nearest(value, step_direction_words.size())].value;
        break;
    case StepSequencerSetting::glide: sequencer.glide = within(value, 0.0, 1.0); break;
    case StepSequencerSetting::randomness: sequencer.randomness = within(value, 0.0, 1.0); break;
    case StepSequencerSetting::gate_length:
        sequencer.gate_length = within(value, 0.0, StepSequencer::max_gate_length);
        break;
    case StepSequencerSetting::trigger:
        sequencer.trigger_s =
            within(value, StepSequencer::min_trigger, StepSequencer::max_trigger);
        break;
    case StepSequencerSetting::semitones: sequencer.semitones = nearest(value, 2) == 1; break;
    default: break;
    }
}

double cv_input_of(const EffectSetting& setting, double value) noexcept
{
    return setting.volts ? value : setting.range().travel_of(value);
}

void set_modulator_setting(RandomModulator& random, std::size_t setting, double value) noexcept
    EVENFLOW_REALTIME
{
    switch (setting) {
    case RandomSetting::algorithm:
        random.algorithm =
            random_algorithm_words[nearest(value, random_algorithm_words.size())].value;
        break;
    case RandomSetting::rate:
        random.rate_hz =
            within(value, RandomModulator::min_rate_hz, RandomModulator::max_rate_hz);
        break;
    case RandomSetting::synced: random.synced = nearest(value, 2) == 1; break;
    case RandomSetting::length:
        random.length = lfo_cycle_words[nearest(value, lfo_cycle_words.size())].value;
        break;
    case RandomSetting::glide: random.glide = within(value, 0.0, 1.0); break;
    case RandomSetting::step_size:
        random.step_size = within(value, RandomModulator::min_step_size, 1.0);
        break;
    case RandomSetting::values:
        random.values =
            static_cast<int>(std::lround(within(value, 1.0, RandomModulator::max_values)));
        break;
    case RandomSetting::change: random.change = within(value, 0.0, 1.0); break;
    case RandomSetting::density: random.density = within(value, 0.0, 1.0); break;
    default: break;
    }
}

void set_modulator_setting(Follower& follower, std::size_t setting, double value) noexcept
    EVENFLOW_REALTIME
{
    switch (setting) {
    case FollowerSetting::gain:
        follower.gain_db = within(value, Follower::min_gain_db, Follower::max_gain_db);
        break;
    case FollowerSetting::low_cut: follower.low_cut = nearest(value, 2) == 1; break;
    case FollowerSetting::low_cut_hz:
        follower.low_cut_hz = within(value, Follower::min_cut_hz, Follower::max_cut_hz);
        break;
    case FollowerSetting::high_cut: follower.high_cut = nearest(value, 2) == 1; break;
    case FollowerSetting::high_cut_hz:
        follower.high_cut_hz = within(value, Follower::min_cut_hz, Follower::max_cut_hz);
        break;
    case FollowerSetting::detect:
        follower.detect = follower_detect_words[nearest(value, follower_detect_words.size())].value;
        break;
    case FollowerSetting::rise: follower.rise_s = within(value, 0.0, Follower::max_time_s); break;
    case FollowerSetting::fall: follower.fall_s = within(value, 0.0, Follower::max_time_s); break;
    case FollowerSetting::scale:
        follower.scale = follower_scale_words[nearest(value, follower_scale_words.size())].value;
        break;
    case FollowerSetting::floor:
        follower.floor_db = within(value, Follower::min_level_db, Follower::max_level_db);
        break;
    case FollowerSetting::ceiling:
        follower.ceiling_db = within(value, Follower::min_level_db, Follower::max_level_db);
        break;
    case FollowerSetting::delay_synced: follower.delay_synced = nearest(value, 2) == 1; break;
    case FollowerSetting::delay:
        follower.delay_s = within(value, 0.0, Follower::max_delay_s);
        break;
    case FollowerSetting::delay_note:
        follower.delay_note =
            follower_delay_words[nearest(value, follower_delay_words.size())].value;
        break;
    default: break;
    }
}

} // namespace evenflow::engine
