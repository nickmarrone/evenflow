// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What every Modulator has, whatever its kind (MOD-17, MOD-19, MOD-20): a name, a
// colour, an on/off switch, Level and Bias, and the settings that are its
// Destinations.

#include <evenflow/engine/attenuverter.hpp>
#include <evenflow/engine/bernoulli_gate.hpp>
#include <evenflow/engine/colour.hpp>
#include <evenflow/engine/cv_range.hpp>
#include <evenflow/engine/cv_slopes.hpp>
#include <evenflow/engine/cv_tool.hpp>
#include <evenflow/engine/div_mult.hpp>
#include <evenflow/engine/envelope.hpp>
#include <evenflow/engine/keyframes.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/logic.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/follower.hpp>
#include <evenflow/engine/gate_sequencer.hpp>
#include <evenflow/engine/hardware_cv_in.hpp>
#include <evenflow/engine/hardware_cv_out.hpp>
#include <evenflow/engine/hold.hpp>
#include <evenflow/engine/noise.hpp>
#include <evenflow/engine/notes_to_cv.hpp>
#include <evenflow/engine/quantizer.hpp>
#include <evenflow/engine/random_modulator.hpp>
#include <evenflow/engine/rectifier.hpp>
#include <evenflow/engine/segments.hpp>
#include <evenflow/engine/slew.hpp>
#include <evenflow/engine/step_sequencer.hpp>
#include <evenflow/engine/vca.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace evenflow::engine {

struct EffectSetting;

// A Modulator's stable identity, unique across the Project like every other id,
// so a Source can name it wherever it lives: on a track, Main included, or on the
// Project. Moving it to another owner keeps it (MOD-18).
enum class ModulatorId : std::uint64_t {};
enum class TrackId : std::uint64_t; // project.hpp

// Clip Modulation (CLM-1): it puts out what the clip that its track plays has for it
// (ClipCurve), and 0 without one. Only among an Audio or MIDI Track's own Modulators.
struct ClipModulation {
    // How many a track may have.
    static constexpr std::size_t most = 8;

    template <typename Self, typename Settings>
    static void describe(Self&, Settings&)
    {
    }

    friend bool operator==(const ClipModulation&, const ClipModulation&) = default;
};
inline void check_settings(const ClipModulation&) noexcept {}

// What a Modulator is.
using ModulatorKind =
    std::variant<Lfo, Envelope, StepSequencer, Follower, RandomModulator, ClipModulation, Attenuverter,
                 NotesToCv, Vca, Rectifier, Logic, Compare, DivMult,
                 BernoulliGate, Noise, Hold, Slew, Quantizer, Keyframes, Segments, GateSequencer,
                 HardwareCvIn, HardwareCvOut>;

// Whether its outputs are those of SlopeOutput.
[[nodiscard]] constexpr bool has_slopes(const ModulatorKind& kind) noexcept
{
    return std::holds_alternative<Lfo>(kind) || std::holds_alternative<Envelope>(kind);
}

struct Modulator {
    ModulatorId id{};
    // Never empty once it is in a Project, which names a new one "LFO 1", "LFO 2",
    // ... by the first number its owner has not given another.
    std::string name{};
    // The number of its tag (MOD-23), such as 2 in "L2": unique in the Project among those
    // of its kind. The Project gives it, and keeps it; 0 until then.
    int tag = 0;
    // Empty: its owner's colour, as a clip's is (AUD-45).
    std::optional<Colour> colour{};
    // Switched off, its Amounts fade away and add nothing (MOD-17). It goes on
    // running all the same, so that it comes back where it would have been.
    bool on = true;
    // MOD-20, LFO-6: what the output is multiplied by, from 0 to 1, and then
    // shifted by, from -1 to +1; it goes no further than its ends.
    double level = 1.0;
    double bias = 0.0;
    ModulatorKind kind{};
    // VOX-1: a copy for each voice, which the gate of its note starts, if that is patched to it.
    // Only where there are notes: anywhere but on a MIDI Track or a Stack inside one, and
    // for a follower, it does nothing (Project::per_voice()).
    bool per_voice = false;
    // The range of each output (TOOL-43). Those after the last here have the usual one.
    struct Output {
        OutputRange range = OutputRange::usual;

        template <typename Self, typename Settings>
        static void describe(Self& output, Settings& settings)
        {
            settings.word("range", output.range, output_range_words);
        }

        friend bool operator==(const Output&, const Output&) = default;
    };
    std::vector<Output> outputs{};
    // Where its card stands in the CV tab (TOOL-41), once the user has moved it: of its upper
    // left corner, in points. Until then, and that of a copy, the tab finds a place for it.
    struct Place {
        static constexpr double most = 100'000.0; // either way
        double x = 0.0;
        double y = 0.0;

        template <typename Self, typename Settings>
        static void describe(Self& place, Settings& settings)
        {
            settings.number("x", place.x, -most, most);
            settings.number("y", place.y, -most, most);
        }

        friend bool operator==(const Place&, const Place&) = default;
    };
    std::optional<Place> place{};

    // What the file holds of it besides its id, its kind and its colour.
    template <typename Self, typename Settings>
    static void describe(Self& modulator, Settings& settings)
    {
        settings.text("name", modulator.name);
        settings.flag("on", modulator.on, true);
        settings.number("level", modulator.level, 0.0, 1.0);
        settings.number("bias", modulator.bias, -1.0, 1.0);
        settings.flag("per_voice", modulator.per_voice, false);
    }

    [[nodiscard]] const Lfo* lfo() const noexcept { return std::get_if<Lfo>(&kind); }
    [[nodiscard]] Lfo* lfo() noexcept { return std::get_if<Lfo>(&kind); }
    [[nodiscard]] const Envelope* envelope() const noexcept
    {
        return std::get_if<Envelope>(&kind);
    }
    [[nodiscard]] Envelope* envelope() noexcept { return std::get_if<Envelope>(&kind); }
    [[nodiscard]] const StepSequencer* step_sequencer() const noexcept
    {
        return std::get_if<StepSequencer>(&kind);
    }
    [[nodiscard]] StepSequencer* step_sequencer() noexcept
    {
        return std::get_if<StepSequencer>(&kind);
    }
    [[nodiscard]] const Follower* follower() const noexcept
    {
        return std::get_if<Follower>(&kind);
    }
    [[nodiscard]] Follower* follower() noexcept { return std::get_if<Follower>(&kind); }
    [[nodiscard]] const RandomModulator* random() const noexcept
    {
        return std::get_if<RandomModulator>(&kind);
    }
    [[nodiscard]] RandomModulator* random() noexcept
    {
        return std::get_if<RandomModulator>(&kind);
    }

    [[nodiscard]] const Attenuverter* attenuverter() const noexcept
    {
        return std::get_if<Attenuverter>(&kind);
    }
    [[nodiscard]] Attenuverter* attenuverter() noexcept
    {
        return std::get_if<Attenuverter>(&kind);
    }

    [[nodiscard]] const NotesToCv* notes_to_cv() const noexcept
    {
        return std::get_if<NotesToCv>(&kind);
    }
    [[nodiscard]] NotesToCv* notes_to_cv() noexcept { return std::get_if<NotesToCv>(&kind); }

    [[nodiscard]] bool of_clips() const noexcept
    {
        return std::holds_alternative<ClipModulation>(kind);
    }

    // Of one of its outputs: 0 to 10 V for an envelope, a follower and those that a CV tool
    // says are, such as a gate, unless the user has chosen another, and -5 to +5 V for all others.
    [[nodiscard]] constexpr CvRange range(std::size_t output = 0) const noexcept
    {
        const bool one_way =
            std::holds_alternative<Envelope>(kind) || std::holds_alternative<Follower>(kind)
            || (std::holds_alternative<StepSequencer>(kind) && output == StepSequencer::gate_output)
            || (std::holds_alternative<Lfo>(kind) && output != SlopeOutput::value)
            || std::visit(
                [output]<typename Kind>(const Kind& tool) {
                    if constexpr (CvTool<Kind>) {
                        return tool.one_way(output);
                    } else {
                        return false;
                    }
                },
                kind);
        return range_for(output < outputs.size() ? outputs[output].range : OutputRange::usual,
                         one_way ? cv_unipolar : cv_bipolar);
    }

    friend bool operator==(const Modulator&, const Modulator&) = default;
};

// The word for its kind in the file, and its name: "lfo" and "LFO", "step_sequencer" and
// "Sequencer". And one of the kind that has the word, as a new one is, or nothing.
[[nodiscard]] std::optional<ModulatorKind> modulator_kind_for(std::string_view word);
[[nodiscard]] std::string modulator_kind_words(); // all of them, for a message
[[nodiscard]] const char* modulator_kind_word(const ModulatorKind& kind) noexcept;
[[nodiscard]] const char* modulator_kind_name(const ModulatorKind& kind) noexcept;
// Where a setting or an output of the one is in the other, which is the same module changed:
// they move with the piece of it that they are of (TOOL-26). None if that is gone.
[[nodiscard]] std::optional<std::size_t> moved_setting(const ModulatorKind& from,
                                                       const ModulatorKind& to,
                                                       std::size_t setting);
[[nodiscard]] std::optional<std::size_t> moved_output(const ModulatorKind& from,
                                                      const ModulatorKind& to,
                                                      std::size_t output);
// How many outputs one of this kind has, and the name of each, empty where there is only one
// (TOOL-4). A CV tool says them.
[[nodiscard]] std::size_t output_count(const ModulatorKind& kind) noexcept;
[[nodiscard]] std::string module_output_name(const ModulatorKind& kind, std::size_t output);
// Whether that output only ever is a gate, on or off (TOOL-33).
[[nodiscard]] bool is_gate_output(const ModulatorKind& kind, std::size_t output) noexcept;
// Whether it has the Level and Bias of its one output (MOD-20). The CV tools do not: they put
// out what they make of their inputs, or pitches and gates.
[[nodiscard]] constexpr bool has_level_and_bias(const ModulatorKind& kind) noexcept
{
    return std::visit([]<typename Kind>(const Kind&) { return !CvTool<Kind>; }, kind);
}
// Whether it takes notes (TOOL-51), and whether there can be a copy of it for each voice
// (TOOL-6).
[[nodiscard]] constexpr bool takes_notes(const ModulatorKind& kind) noexcept
{
    return std::holds_alternative<NotesToCv>(kind) || std::holds_alternative<Quantizer>(kind);
}
// Of one that takes notes, whether CV comes in by the three jacks (TOOL-51): not where it has
// inputs of its own for the same.
[[nodiscard]] constexpr bool has_notes_jacks(const ModulatorKind& kind) noexcept
{
    return std::holds_alternative<NotesToCv>(kind);
}
[[nodiscard]] constexpr bool sends_notes(const ModulatorKind& kind) noexcept
{
    return std::holds_alternative<Quantizer>(kind) || std::holds_alternative<GateSequencer>(kind);
}
[[nodiscard]] constexpr bool can_run_per_voice(const ModulatorKind& kind) noexcept
{
    return std::holds_alternative<Lfo>(kind) || std::holds_alternative<Envelope>(kind)
           || std::holds_alternative<StepSequencer>(kind)
           || std::holds_alternative<RandomModulator>(kind);
}
// What its tag starts with (MOD-23), another letter for each kind, such as L.
[[nodiscard]] char modulator_letter(const ModulatorKind& kind) noexcept;
// What a new one's name starts with, before its number: "LFO ", or for the
// Project's own "Project LFO "; likewise for an envelope.
[[nodiscard]] std::string modulator_stem(const ModulatorKind& kind, bool projects);
// Whether its name is still the one it got with its tag, and so follows that (MOD-23): "LFO 2"
// for L2.
[[nodiscard]] bool is_named_by_tag(const Modulator& modulator);

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const Modulator& modulator);

// The places of a Modulator's settings that are Destinations (MOD-19): Level and
// Bias, which every one has, and then its kind's. The LFO's x10 switch is not one:
// it is a range of the Rate control, not something the output does.
struct ModulatorSetting {
    static constexpr std::size_t level = 0;
    static constexpr std::size_t bias = 1;
};
struct LfoSetting {
    static constexpr std::size_t waveform = 2;
    static constexpr std::size_t rate = 3;
    static constexpr std::size_t synced = 4;
    static constexpr std::size_t cycle = 5;
    static constexpr std::size_t phase = 6;
    static constexpr std::size_t shape = 7;
    static constexpr std::size_t steps = 8; // its place in "Off", "2", ... "24"
    static constexpr std::size_t jitter = 9;
    static constexpr std::size_t smooth = 10;
    static constexpr std::size_t hold = 11;
    static constexpr std::size_t gate = 12;
    static constexpr std::size_t count = 13;
};
struct EnvelopeSetting {
    static constexpr std::size_t delay = 2;
    static constexpr std::size_t attack = 3;
    static constexpr std::size_t hold = 4;
    static constexpr std::size_t decay = 5;
    static constexpr std::size_t sustain = 6;
    static constexpr std::size_t release = 7;
    static constexpr std::size_t attack_curve = 8;
    static constexpr std::size_t decay_curve = 9;
    static constexpr std::size_t release_curve = 10;
    static constexpr std::size_t mode = 11;
    static constexpr std::size_t loop = 12;
    static constexpr std::size_t from_zero = 13;
    static constexpr std::size_t velocity = 14;
    static constexpr std::size_t legato = 15;
    static constexpr std::size_t gate = 16;
    static constexpr std::size_t gate_velocity = 17;
    static constexpr std::size_t count = 18;
};
// A step sequencer's steps are not Destinations; its other settings are.
struct StepSequencerSetting {
    static constexpr std::size_t rate = 2;
    static constexpr std::size_t synced = 3;
    static constexpr std::size_t length = 4;
    static constexpr std::size_t direction = 5;
    static constexpr std::size_t glide = 6;
    static constexpr std::size_t randomness = 7;
    static constexpr std::size_t gate_length = 8;
    static constexpr std::size_t trigger = 9;
    static constexpr std::size_t semitones = 10;
    static constexpr std::size_t gate = 11;
    static constexpr std::size_t count = 12;
};
// What a follower listens to is not a Destination; its other settings are.
struct FollowerSetting {
    static constexpr std::size_t gain = 2;
    static constexpr std::size_t low_cut = 3;
    static constexpr std::size_t low_cut_hz = 4;
    static constexpr std::size_t high_cut = 5;
    static constexpr std::size_t high_cut_hz = 6;
    static constexpr std::size_t detect = 7;
    static constexpr std::size_t rise = 8;
    static constexpr std::size_t fall = 9;
    static constexpr std::size_t scale = 10;
    static constexpr std::size_t floor = 11;
    static constexpr std::size_t ceiling = 12;
    static constexpr std::size_t delay_synced = 13;
    static constexpr std::size_t delay = 14;
    static constexpr std::size_t delay_note = 15;
    static constexpr std::size_t count = 16;
};
// Which sequence a random Modulator plays is not a Destination; its other settings are.
struct RandomSetting {
    static constexpr std::size_t algorithm = 2;
    static constexpr std::size_t rate = 3;
    static constexpr std::size_t synced = 4;
    static constexpr std::size_t length = 5;
    static constexpr std::size_t glide = 6;
    static constexpr std::size_t step_size = 7;
    static constexpr std::size_t values = 8;
    static constexpr std::size_t change = 9;
    static constexpr std::size_t density = 10;
    static constexpr std::size_t gate = 11;
    static constexpr std::size_t count = 12;
};

// The place of the setting that is the gate which starts one of this kind (TOOL-47), and of the
// one that says how hard, in volts. They are inputs only: a cable or automation goes into them,
// and the Modulator keeps no value of its own there. With nothing in the latter it is as hard as
// the notes whose gate it is, or as can be. Nothing for a kind without one.
[[nodiscard]] std::optional<std::size_t> gate_setting(const ModulatorKind& kind) noexcept;
[[nodiscard]] std::optional<std::size_t> gate_velocity_setting(const ModulatorKind& kind) noexcept;

// Those of a Modulator of this kind, in their order; their values are numbers, as
// an effect's are (EffectSetting).
[[nodiscard]] std::span<const EffectSetting> modulator_settings(const ModulatorKind& kind) noexcept;
// The same of one kind, such as Lfo, for the audio thread.
template <typename Kind>
[[nodiscard]] std::span<const EffectSetting> settings_of_kind() noexcept EVENFLOW_REALTIME;
template <>
[[nodiscard]] std::span<const EffectSetting> settings_of_kind<Lfo>() noexcept EVENFLOW_REALTIME;
template <>
[[nodiscard]] std::span<const EffectSetting> settings_of_kind<Envelope>() noexcept
    EVENFLOW_REALTIME;
template <>
[[nodiscard]] std::span<const EffectSetting> settings_of_kind<StepSequencer>() noexcept
    EVENFLOW_REALTIME;
template <>
[[nodiscard]] std::span<const EffectSetting> settings_of_kind<RandomModulator>() noexcept
    EVENFLOW_REALTIME;
template <>
[[nodiscard]] std::span<const EffectSetting> settings_of_kind<Follower>() noexcept
    EVENFLOW_REALTIME;
// The value of one, as modulation has it.
[[nodiscard]] double modulator_setting(const Modulator& modulator, std::size_t setting) noexcept;
// Sets one of an LFO's own settings from such a value: a list or a switch to its
// nearest step. Level and Bias are the Modulator's.
void set_modulator_setting(Lfo& lfo, std::size_t setting, double value) noexcept EVENFLOW_REALTIME;
// The same for an envelope's.
void set_modulator_setting(Envelope& envelope, std::size_t setting, double value) noexcept
    EVENFLOW_REALTIME;
// And for a step sequencer's.
void set_modulator_setting(StepSequencer& sequencer, std::size_t setting,
                           double value) noexcept EVENFLOW_REALTIME;
// And for a follower's.
void set_modulator_setting(Follower& follower, std::size_t setting, double value) noexcept
    EVENFLOW_REALTIME;
// And for a random Modulator's.
void set_modulator_setting(RandomModulator& random, std::size_t setting, double value) noexcept
    EVENFLOW_REALTIME;
// The CV tools do that by themselves (cv_tool.hpp).

} // namespace evenflow::engine
