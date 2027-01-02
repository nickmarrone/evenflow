// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Modulation in the document (ADR 0010): Modulators, and the Amounts that
// connect a Modulation Source to a Destination.

#include <optional>
#include <evenflow/engine/modulator.hpp>

#include <cstddef>
#include <cstdint>
#include <variant>

namespace evenflow::engine {

enum class TrackId : std::uint64_t;
enum class DeviceId : std::uint64_t;
enum class LayerId : std::uint64_t;
enum class MacroId : std::uint64_t; // devices.hpp

// An Amount's stable identity, unique across the Project like every other id.
enum class AmountId : std::uint64_t {};

// What a voice of a pitch and gate device puts out (CV-10).
enum class VoiceOutput : std::uint8_t { pitch, gate, velocity };

// One of them as a Modulation Source (CV-17), whether or not it goes to a CV
// output. The gate is unipolar: 1 while its output is high, else 0. So is the
// velocity: from 0 for velocity 1 to 1 for velocity 127. The pitch is bipolar: 0
// at 0 V, and -1 and +1 `pitch_octaves` below and above it, where it stays beyond;
// it is the pitch played, without what modulation adds to it.
struct VoiceSource {
    static constexpr double pitch_octaves = 5.0;

    DeviceId device{};
    std::size_t voice = 0; // from 0
    VoiceOutput output = VoiceOutput::pitch;

    friend bool operator==(const VoiceSource&, const VoiceSource&) = default;
};

// What every note of a MIDI Track has of its own (VOX-2).
// The gate is on
// while the voice's note is held; for what has no voices, while any note of the track is, and
// each note strikes it (TOOL-47).
enum class NoteValue : std::uint8_t {
    velocity,
    pitch,
    random,
    gate,
    bend,
    pressure,
    slide,
    release
};

// One of them as a Modulation Source, a value for each voice. The velocity is unipolar:
// from 0 for velocity 1 to 1 for velocity 127. The pitch is bipolar: 0 at note 60, and -1
// and +1 five octaves below and above it, where it stays beyond. The random value is
// bipolar, and drawn when the note starts. Of its expression (MPE-7) the bend is bipolar on the
// scale of the pitch, the others unipolar; so is its release velocity, which is 0 until then.
struct NoteValueSource {
    static constexpr int middle_pitch = 60;
    static constexpr double pitch_octaves = 5.0;

    TrackId track{};
    NoteValue value = NoteValue::velocity;

    friend bool operator==(const NoteValueSource&, const NoteValueSource&) = default;
};

// The launches on a track that has clips, as a gate (TOOL-47): on from each start of a clip
// until it stops.
struct LaunchSource {
    TrackId track{};

    friend bool operator==(const LaunchSource&, const LaunchSource&) = default;
};
// The transport as a gate: on while it runs.
struct TransportSource {
    friend bool operator==(const TransportSource&, const TransportSource&) = default;
};

// Whether an effect that is a gate is open (GAT-3), one block late.
struct OpenGateSource {
    DeviceId device{};

    friend bool operator==(const OpenGateSource&, const OpenGateSource&) = default;
};

// An output of a module (TOOL-4), by its place among them; its first, unless it says another.
struct ModuleOutput {
    // Not explicit: a module with one output is known by its id alone.
    constexpr ModuleOutput(ModulatorId of = {}, std::size_t which = 0) noexcept // NOLINT
        : module(of), output(which)
    {
    }

    ModulatorId module{};
    std::size_t output = 0; // from 0

    friend bool operator==(const ModuleOutput&, const ModuleOutput&) = default;
};

// A Modulation Source: an output of a Modulator, what a voice puts out, a Macro of a
// Stack (MAC-1), whose output is its value, what every note of a track has, or a gate.
using ModulationSource = std::variant<ModuleOutput, VoiceSource, MacroId, NoteValueSource,
                                      LaunchSource, TransportSource, OpenGateSource>;

// Whether the Source puts out 0 to 1, rather than -1 to +1. Of an output of a module its range
// says that, which Project::goes_one_way() looks at.
[[nodiscard]] constexpr bool is_unipolar(const ModulationSource& source) noexcept
{
    const auto* const voice = std::get_if<VoiceSource>(&source);
    if (const auto* const note = std::get_if<NoteValueSource>(&source)) {
        return note->value != NoteValue::pitch && note->value != NoteValue::random
               && note->value != NoteValue::bend;
    }
    return std::holds_alternative<MacroId>(source)
           || std::holds_alternative<LaunchSource>(source)
           || std::holds_alternative<TransportSource>(source)
           || std::holds_alternative<OpenGateSource>(source)
           || (voice != nullptr && voice->output != VoiceOutput::pitch);
}

// A Destination: what Modulation Amounts move. Main's volume joins these later.

// A track's volume (MIX-6).
struct TrackVolumeDestination {
    TrackId track{};

    friend bool operator==(const TrackVolumeDestination&, const TrackVolumeDestination&) = default;
};
// A track's pan (MIX-6), from -1, hard left, to +1.
struct TrackPanDestination {
    TrackId track{};

    friend bool operator==(const TrackPanDestination&, const TrackPanDestination&) = default;
};
// A track's mute (MIX-6), a switch (MOD-8): 0 is off and 1 muted.
struct TrackMuteDestination {
    TrackId track{};

    friend bool operator==(const TrackMuteDestination&, const TrackMuteDestination&) = default;
};
// The level of a track's Send to a Return (SEND-3).
struct SendLevelDestination {
    TrackId track{};
    TrackId to{};

    friend bool operator==(const SendLevelDestination&, const SendLevelDestination&) = default;
};
// The level of a CV level device (CV-20).
struct CvLevelDestination {
    DeviceId device{};

    friend bool operator==(const CvLevelDestination&, const CvLevelDestination&) = default;
};
// The strength of an Amount (MOD-7), from -1 to +1. Only an Offset has one: on a
// Range mapping it does nothing, until that is an Offset again.
struct AmountDestination {
    AmountId amount{};

    friend bool operator==(const AmountDestination&, const AmountDestination&) = default;
};
// A parameter of a plugin (PLG-20), by the id the plugin gives it. Its values are
// the plugin's plain ones. It does nothing while the plugin is missing, or
// where that parameter cannot be modulated.
struct PluginParameterDestination {
    DeviceId device{};
    std::uint32_t parameter = 0;

    friend bool operator==(const PluginParameterDestination&,
                           const PluginParameterDestination&) = default;
};
// The pitch of a voice of a pitch and gate device (CV-17): what modulation adds to
// the pitch played, in semitones, so the Base Value is always 0.
struct VoicePitchDestination {
    static constexpr double max_semitones = 12.0;

    DeviceId device{};
    std::size_t voice = 0; // from 0

    friend bool operator==(const VoicePitchDestination&, const VoicePitchDestination&) = default;
};
// A setting of an effect that comes with Evenflow (FX-2), by its place in that
// effect's table (effects.hpp).
struct EffectSettingDestination {
    DeviceId device{};
    std::size_t setting = 0;

    friend bool operator==(const EffectSettingDestination&,
                           const EffectSettingDestination&) = default;
};
// A setting of a Modulator (MOD-19), by its place in its kind's table
// (modulator_settings()): one Modulator can move another, or itself.
struct ModulatorSettingDestination {
    ModulatorId modulator{};
    std::size_t setting = 0;

    friend bool operator==(const ModulatorSettingDestination&,
                           const ModulatorSettingDestination&) = default;
};
// The volume, pan or mute of a Layer of a Stack (STK-10), with the ranges of a
// track's.
enum class LayerSetting : std::uint8_t { volume, pan, mute };
struct LayerSettingDestination {
    LayerId layer{};
    LayerSetting setting = LayerSetting::volume;

    friend bool operator==(const LayerSettingDestination&,
                           const LayerSettingDestination&) = default;
};
// The Layer Selector of a Stack (STK-22), a whole number from 0 to 127.
struct LayerSelectorDestination {
    DeviceId stack{};

    friend bool operator==(const LayerSelectorDestination&,
                           const LayerSelectorDestination&) = default;
};
// The value of a Macro (MAC-4), from 0 to 1.
struct MacroDestination {
    MacroId macro{};

    friend bool operator==(const MacroDestination&, const MacroDestination&) = default;
};
// Main's volume (MIX-14), with the range of a track's.
struct MainVolumeDestination {
    friend bool operator==(const MainVolumeDestination&, const MainVolumeDestination&) = default;
};
// Main's crossfader (XFD-1), from -1 at A to +1 at B.
struct CrossfaderDestination {
    friend bool operator==(const CrossfaderDestination&, const CrossfaderDestination&) = default;
};
// The Project's amount of groove (GRV-4), from 0 to 1.3.
struct GrooveAmountDestination {
    friend bool operator==(const GrooveAmountDestination&,
                           const GrooveAmountDestination&) = default;
};
// What takes notes (TOOL-51): a MIDI Track, a Layer that is on one, or a module.
using NotesInput = std::variant<TrackId, LayerId, ModulatorId>;
// What it takes as CV, in volts, patched straight in. On a track the notes that these make are
// as if they had been played (TOOL-52).
enum class NotesJack : std::uint8_t { pitch, gate, velocity };
struct NotesJackDestination {
    NotesInput to{};
    NotesJack jack = NotesJack::pitch;

    friend bool operator==(const NotesJackDestination&, const NotesJackDestination&) = default;
};
using ModulationDestination =
    std::variant<TrackVolumeDestination, CvLevelDestination, AmountDestination,
                 PluginParameterDestination, VoicePitchDestination, TrackPanDestination,
                 TrackMuteDestination, SendLevelDestination, EffectSettingDestination,
                 ModulatorSettingDestination, LayerSettingDestination,
                 LayerSelectorDestination, MacroDestination, MainVolumeDestination,
                 NotesJackDestination, CrossfaderDestination, GrooveAmountDestination>;

// What sends notes: a MIDI Track, or a module.
using NotesSource = std::variant<TrackId, ModulatorId>;
// A cable that carries notes, any number at once (TOOL-49).
// One that carries CV is a ModulationAmount: so a cable stays what it is (TOOL-50).
enum class NotesCableId : std::uint64_t {};
struct NotesCable {
    NotesCableId id{};
    NotesSource from{};
    NotesInput to{};

    friend bool operator==(const NotesCable&, const NotesCable&) = default;
};

// How an Amount moves its Destination (ADR 0010): an Offset adds to the Base
// Value, and a Range mapping sets it (MOD-3), in place of the control. By octaves
// (TOOL-45, 1 V/oct in the window) it adds one octave for each volt of the Source, to a
// Destination that is a pitch or a frequency.
enum class ModulationMode : std::uint8_t { offset, range, octaves };

// A Modulation Amount: one connection from a Source to a Destination.
struct ModulationAmount {
    // An Offset's strength runs from -100 % to +100 % of the Destination's
    // range (MOD-2).
    static constexpr double min_strength = -1.0;
    static constexpr double max_strength = 1.0;
    // A new mapping's strength (proposed).
    static constexpr double default_strength = 0.25;
    // The curve runs from -100 % to +100 % (MOD-4).
    static constexpr double min_curve = -1.0;
    static constexpr double max_curve = 1.0;

    AmountId id{};
    ModulationSource source;
    ModulationDestination destination;
    ModulationMode mode = ModulationMode::offset;
    // An Offset's: a fraction of the Destination's full range, applied to the
    // Source's output (MOD-2). A mapping that is no Offset has the default one.
    double strength = default_strength;
    // A Range mapping's (MOD-3): where the Source's lowest and highest output put
    // the Destination, in its own units: a volume or a Send's level in dB, -infinity
    // for silence, a CV level in volts, an Amount's strength, a plugin parameter's plain value, the
    // semitones added to a voice's pitch, a pan from -1 to +1, a mute's 0 or 1, or
    // the value of an effect's or a Modulator's setting.
    // The minimum may be above the maximum. An Offset has 0.
    double minimum = 0.0;
    double maximum = 0.0;
    // How the Source's output is bent on its way (MOD-4): 0 is straight. By octaves it
    // is not bent, nor made one way, and only keeps these.
    double curve = 0.0;
    // The output goes from 0 to 1 rather than from -1 to +1, so that an Offset
    // moves its Destination one way only (MOD-16). A Range mapping goes one way
    // in any case, and only keeps this.
    bool unipolar = false;

    friend bool operator==(const ModulationAmount&, const ModulationAmount&) = default;
};

// How late an Amount's modulation gets to its Destination, against the audio there
// (FOL-7, FOL-8): `frames` where its Source is made from audio that arrives later than
// the Destination's, and `block` where it closes a loop and goes by the block before.
struct ModulationLateness {
    std::size_t frames = 0;
    bool block = false;

    friend bool operator==(const ModulationLateness&, const ModulationLateness&) = default;
};

// Where a Destination is now, as Engine::modulated() and Engine::driven_base() say it.
struct DestinationReading {
    ModulationDestination destination;
    std::optional<double> modulated;
    std::optional<double> base;
};

// What kinds of Amount reach a Destination (MOD-6).
struct DestinationAmounts {
    bool offsets = false; // modulated
    bool range = false;   // driven, its own control set aside (MOD-5)

    [[nodiscard]] bool any() const noexcept { return offsets || range; }
};

} // namespace evenflow::engine
