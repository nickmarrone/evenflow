// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What every Modulator has, whatever its kind (MOD-17, MOD-19, MOD-20): a name, a
// colour, an on/off switch, Level and Bias, and the settings that are its
// Destinations.

#include <evenflow/engine/attenuverter.hpp>
#include <evenflow/engine/bernoulli_gate.hpp>
#include <evenflow/engine/clip_modulation.hpp>
#include <evenflow/engine/colour.hpp>
#include <evenflow/engine/cv_range.hpp>
#include <evenflow/engine/module_kind.hpp>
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

// A Modulator's stable identity, unique across the Project like every other id,
// so a Source can name it wherever it lives: on a track, Main included, or on the
// Project. Moving it to another owner keeps it (MOD-18).
enum class ModulatorId : std::uint64_t {};
enum class TrackId : std::uint64_t; // project.hpp

// What a Modulator is.
using ModulatorKind =
    std::variant<Lfo, Envelope, StepSequencer, Follower, RandomModulator, ClipModulation, Attenuverter,
                 NotesToCv, Vca, Rectifier, Logic, Compare, DivMult,
                 BernoulliGate, Noise, Hold, Slew, Quantizer, Keyframes, Segments, GateSequencer,
                 HardwareCvIn, HardwareCvOut>;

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
    // The row of the CV tab that its strip stands in (TOOL-68), from the top; in the row they are
    // in the order that their owner has them in. Rows may have gaps, which do not show.
    static constexpr int max_rows = 64;
    int row = 0;

    // What the file holds of it besides its id, its kind and its colour.
    template <typename Self, typename Settings>
    static void describe(Self& modulator, Settings& settings)
    {
        settings.text("name", modulator.name);
        settings.whole("row", modulator.row, 0, max_rows - 1);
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

    // Of one of its outputs: 0 to 10 V for those that its kind says are, such as an envelope or a
    // gate, unless the user has chosen another, and -5 to +5 V for all others.
    [[nodiscard]] constexpr CvRange range(std::size_t output = 0) const noexcept
    {
        const bool one_way =
            std::visit([output](const auto& of) { return of.one_way(output); }, kind);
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
// (TOOL-4).
[[nodiscard]] std::size_t output_count(const ModulatorKind& kind) noexcept;
[[nodiscard]] std::string module_output_name(const ModulatorKind& kind, std::size_t output);
// Whether that output only ever is a gate, on or off (TOOL-33).
[[nodiscard]] bool is_gate_output(const ModulatorKind& kind, std::size_t output) noexcept;
// Whether it has the Level and Bias of its first output (MOD-20).
[[nodiscard]] constexpr bool has_level_and_bias(const ModulatorKind& kind) noexcept
{
    return std::visit([]<typename Kind>(const Kind&) { return shaped<Kind>; }, kind);
}
// Whether it takes notes (TOOL-51), and whether there can be a copy of it for each voice
// (TOOL-6).
[[nodiscard]] constexpr bool takes_notes(const ModulatorKind& kind) noexcept
{
    return std::visit(
        []<typename Kind>(const Kind&) { return requires { requires Kind::takes_notes; }; }, kind);
}
// Of one that takes notes, whether CV comes in by the three jacks (TOOL-51): not where it has
// inputs of its own for the same.
[[nodiscard]] constexpr bool has_notes_jacks(const ModulatorKind& kind) noexcept
{
    return std::visit(
        []<typename Kind>(const Kind&) { return requires { requires Kind::has_notes_jacks; }; },
        kind);
}
[[nodiscard]] constexpr bool sends_notes(const ModulatorKind& kind) noexcept
{
    return std::visit(
        []<typename Kind>(const Kind&) { return requires { requires Kind::sends_notes; }; }, kind);
}
[[nodiscard]] constexpr bool can_run_per_voice(const ModulatorKind& kind) noexcept
{
    return std::visit(
        []<typename Kind>(const Kind&) { return requires { requires Kind::runs_per_voice; }; },
        kind);
}
// Whether it can also where its inputs hear what has one value for all (VOX-1, TOOL-73).
[[nodiscard]] constexpr bool hears_any_per_voice(const ModulatorKind& kind) noexcept
{
    return std::visit(
        []<typename Kind>(const Kind&) { return requires { requires Kind::hears_any_per_voice; }; },
        kind);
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

// The place of the setting that is the gate which starts one of this kind (TOOL-47), and of the
// one that says how hard, in volts. They are inputs only: a cable or automation goes into them,
// and the Modulator keeps no value of its own there. With nothing in the latter it is as hard as
// the notes whose gate it is, or as can be. Nothing for a kind without one.
[[nodiscard]] std::optional<std::size_t> gate_setting(const ModulatorKind& kind) noexcept;
[[nodiscard]] std::optional<std::size_t> gate_velocity_setting(const ModulatorKind& kind) noexcept;

// Whether a new one is started by the notes of its track, or by its launches where there are none.
[[nodiscard]] bool notes_start(const ModulatorKind& kind) noexcept;

// Those of a Modulator of this kind, in their order; their values are numbers, as
// an effect's are (EffectSetting).
[[nodiscard]] std::span<const EffectSetting> modulator_settings(const ModulatorKind& kind) noexcept;
// The value of one, as modulation has it.
[[nodiscard]] double modulator_setting(const Modulator& modulator, std::size_t setting) noexcept;

} // namespace evenflow::engine
