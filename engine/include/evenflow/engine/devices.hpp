// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The kinds of Device a track's chain holds, each in one place: its settings,
// their defaults and limits, and how each is written in the Project document.
//
// A kind lists its settings in `describe` (settings.hpp). A new kind is a struct
// like these and a place in `Device`.

#include <evenflow/engine/colour.hpp>
#include <evenflow/engine/effect_type.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/settings.hpp>
#include <evenflow/engine/tap_point.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace evenflow::engine {

// A Device's stable identity, unique across the Project like every other id.
enum class DeviceId : std::uint64_t {};
// A Layer's (STK-5), likewise.
enum class LayerId : std::uint64_t {};
// A Macro's (MAC-1).
enum class MacroId : std::uint64_t {};
// What a device listens to beside the sound it works on (SIDE-2, SIDE-3): any track,
// also its own, or none.
struct Sidechain {
    static constexpr double max_gain_db = 24.0; // down to -infinity

    std::optional<TrackId> source{};
    TapPoint tap = TapPoint::after_effects;
    double gain_db = 0.0;

    friend bool operator==(const Sidechain&, const Sidechain&) = default;
};

// The CV level device (CV-20): a device on any track that sends a voltage to
// one CV output, and passes the track's audio and notes through unchanged
// (CV-21). The output is named, as Projects refer to CV outputs by name
// (CV-3); the CV outputs themselves are device settings that the Project
// never holds (PRJ-5).
struct CvLevelDevice {
    DeviceId id{};
    // What the user calls it (DEV-9); empty for what it is.
    std::string own_name{};
    // The CV output it sends to; none means it sends nothing.
    std::optional<std::string> output{};
    // The level parameter's Base Value, in volts across the output's span: a
    // voltage beyond what the output can produce is clamped there (CV-4).
    double level_volts = 0.0;
    // Whether the sound of its track goes out here as a voltage, on top of the level, and not
    // into the mix (REC-42).
    bool plays_sound = false;

    static constexpr std::string_view kind = "cv_level";
    // What full scale in such a sound is. Another span of the output does not change it.
    static constexpr double sound_volts = 10.0;
    template <typename Self, typename Settings>
    static void describe(Self& device, Settings& settings)
    {
        settings.own_name("own_name", device.own_name);
        settings.output("output", device.output);
        settings.number("level_volts", device.level_volts);
        settings.flag("plays_sound", device.plays_sound, false);
    }

    friend bool operator==(const CvLevelDevice&, const CvLevelDevice&) = default;
};

// How a clock pulse's width is given (CV-31).
enum class ClockWidthMode : std::uint8_t {
    percent,      // a share of the pulse period
    milliseconds, // a fixed time
};
inline constexpr std::array<SettingWord<ClockWidthMode>, 2> clock_width_mode_words{
    {{ClockWidthMode::percent, "percent"}, {ClockWidthMode::milliseconds, "milliseconds"}}};

// The clock output device (CV-30, CV-31, CV-33): a device on any track that
// sends clock pulses to one CV output while the transport runs, and passes the
// track's audio and notes through unchanged. The output is named, as for the CV
// level device. It can also send a reset pulse, when the transport starts or the
// song position is moved while playing, and a run output that is high while the
// transport runs (CV-32); both are optional, and at the pulses' high level.
struct ClockDevice {
    // The rates, in pulses per quarter note (CV-31). Every one divides the
    // tick base (ticks_per_quarter_note) into whole ticks.
    static constexpr std::array<std::uint8_t, 7> rates{1, 2, 4, 8, 12, 24, 48};
    static constexpr std::uint8_t default_rate = 4;
    // A pulse's high level, in volts across the output's span: +5 V, as the
    // pitch and gate device's gate (proposed; the spec leaves it open).
    static constexpr double high_volts = 5.0;
    // The width as a share of the pulse period, in per cent (CV-31). The output
    // always falls at least one frame before the next pulse, whatever the share.
    static constexpr double default_width_percent = 50.0;
    static constexpr double min_width_percent = 1.0;
    static constexpr double max_width_percent = 99.0;
    // The width as a fixed time, in milliseconds (CV-31; the limits are proposed).
    static constexpr double default_width_ms = 5.0;
    static constexpr double min_width_ms = 0.1;
    static constexpr double max_width_ms = 1000.0;
    // The width of a reset pulse, within the same limits (CV-32).
    static constexpr double default_reset_width_ms = 10.0;

    DeviceId id{};
    std::string own_name{};
    // The CV output it sends to; none means it sends nothing.
    std::optional<std::string> output{};
    std::uint8_t pulses_per_quarter = default_rate;
    ClockWidthMode width_mode = ClockWidthMode::percent;
    // Both widths are kept, so switching the mode back finds the other as it was.
    double width_percent = default_width_percent;
    double width_ms = default_width_ms;
    // The reset and run outputs (CV-32); none, the default, sends nothing.
    std::optional<std::string> reset_output{};
    double reset_width_ms = default_reset_width_ms;
    std::optional<std::string> run_output{};

    static constexpr std::string_view kind = "clock";
    template <typename Self, typename Settings>
    static void describe(Self& device, Settings& settings)
    {
        settings.own_name("own_name", device.own_name);
        settings.output("output", device.output);
        settings.choice("pulses_per_quarter", device.pulses_per_quarter, rates);
        settings.word("width_mode", device.width_mode, clock_width_mode_words);
        settings.number("width_percent", device.width_percent, min_width_percent,
                        max_width_percent);
        settings.number("width_ms", device.width_ms, min_width_ms, max_width_ms);
        settings.output("reset_output", device.reset_output);
        settings.number("reset_width_ms", device.reset_width_ms, min_width_ms, max_width_ms);
        settings.output("run_output", device.run_output);
    }

    // Whether `rate` is one of the rates.
    [[nodiscard]] static constexpr bool is_rate(int rate) noexcept
    {
        for (const std::uint8_t allowed : rates) {
            if (allowed == rate) {
                return true;
            }
        }
        return false;
    }

    friend bool operator==(const ClockDevice&, const ClockDevice&) = default;
};

// The CV outputs one voice of the pitch and gate device sends to (CV-10), by
// name as Projects refer to CV outputs (CV-3). An unassigned output (none) is
// simply not sent.
struct PitchGateVoiceOutputs {
    std::optional<std::string> pitch{};
    std::optional<std::string> gate{};
    // Velocity is optional by nature (CV-14): used only when assigned.
    std::optional<std::string> velocity{};
    // So are the note's Pressure and Slide (MPE-7), with the Velocity's highest voltage.
    std::optional<std::string> pressure{};
    std::optional<std::string> slide{};
    // The pitch table of that pitch output that it uses, by name (TUN-10), or none. One that
    // is not there does nothing: the voice plays at 1 V per octave.
    std::optional<std::string> pitch_table{};

    template <typename Self, typename Settings>
    static void describe(Self& voice, Settings& settings)
    {
        settings.output("pitch", voice.pitch);
        settings.output("gate", voice.gate);
        settings.output("velocity", voice.velocity);
        settings.output("pressure", voice.pressure);
        settings.output("slide", voice.slide);
        settings.table("pitch_table", voice.pitch_table);
    }

    friend bool operator==(const PitchGateVoiceOutputs&, const PitchGateVoiceOutputs&) = default;
};

// Which voice of the pitch and gate device plays a new note (CV-15). A note with
// no voice free takes the one held longest, whichever this is (CV-16).
enum class VoiceAllocation : std::uint8_t {
    rotate, // the next free voice in turn
    reuse,  // the voice that last played the same pitch if it is free, or as rotate
    lowest, // the lowest-numbered free voice
};
inline constexpr std::array<SettingWord<VoiceAllocation>, 3> voice_allocation_words{
    {{VoiceAllocation::rotate, "rotate"},
     {VoiceAllocation::reuse, "reuse"},
     {VoiceAllocation::lowest, "lowest"}}};

// The pitch and gate device (CV-10..CV-16): an Instrument for MIDI
// Tracks that turns its notes into voltages on CV outputs, so a MIDI Track can
// play eurorack gear. It takes a MIDI Track's Instrument position, in place of
// a plugin Instrument (takes_instrument_position(), PLG-4).
//
// It has 1 to 16 voices. With one it is monophonic, with last-note priority;
// with more, each plays a note of its own, shared out by `allocation`.
// With an audio input (HWD-2) it brings the sound of the gear into the chain, as a Hardware
// Instrument does.
struct PitchGateDevice {
    // How many voices the device can have (CV-10).
    static constexpr std::size_t max_voices = 16;
    // The note that produces 0 V (CV-11), a MIDI note.
    static constexpr std::uint8_t default_reference_note = 60;
    static constexpr std::uint8_t max_reference_note = 127;
    // Transpose, in semitones either way, and fine tune, in cents either way
    // (CV-11).
    static constexpr int max_transpose = 48;
    static constexpr double max_fine_tune_cents = 100.0;
    // The pitch bend's range, in semitones either way (CV-12).
    static constexpr double default_bend_range = 2.0;
    static constexpr double max_bend_range = 48.0;
    // The gate's high level, in volts (CV-13).
    static constexpr double default_gate_volts = 5.0;
    static constexpr double min_gate_volts = 1.0;
    static constexpr double max_gate_volts = 10.0;
    // How long the gate drops when a voice moves straight to a new note, in
    // milliseconds; 0 turns it off (CV-13; proposed, as is the upper limit).
    static constexpr double default_retrigger_ms = 2.0;
    static constexpr double max_retrigger_ms = 100.0;
    // The voltage velocity 127 gives, and velocity 1 gives 0 V (CV-14).
    static constexpr double default_velocity_max_volts = 5.0;
    static constexpr double min_velocity_max_volts = 0.1;
    static constexpr double max_velocity_max_volts = 10.0;

    DeviceId id{};
    std::string own_name{};
    // One entry for each voice, in voice order; never empty.
    std::vector<PitchGateVoiceOutputs> voices = std::vector<PitchGateVoiceOutputs>(1);
    VoiceAllocation allocation = VoiceAllocation::rotate;
    std::uint8_t reference_note = default_reference_note;
    int transpose = 0;
    double fine_tune_cents = 0.0;
    double bend_range = default_bend_range;
    double gate_volts = default_gate_volts;
    double retrigger_ms = default_retrigger_ms;
    double velocity_max_volts = default_velocity_max_volts;
    // The hardware input that the voices come back on, by name, or none; and as with a Hardware
    // Instrument how loud, and what the gear itself takes (HardwareInstrumentSetting).
    std::optional<std::string> audio_input{};
    double input_gain_db = 0.0;
    double input_time_ms = 0.0;

    static constexpr std::string_view kind = "pitch_gate";
    template <typename Self, typename Settings>
    static void describe(Self& device, Settings& settings)
    {
        settings.own_name("own_name", device.own_name);
        settings.whole("reference_note", device.reference_note, 0, max_reference_note);
        settings.whole("transpose", device.transpose, -max_transpose, max_transpose);
        settings.number("fine_tune_cents", device.fine_tune_cents, -max_fine_tune_cents,
                        max_fine_tune_cents);
        settings.number("bend_range", device.bend_range, 0.0, max_bend_range);
        settings.number("gate_volts", device.gate_volts, min_gate_volts, max_gate_volts);
        settings.number("retrigger_ms", device.retrigger_ms, 0.0, max_retrigger_ms);
        settings.number("velocity_max_volts", device.velocity_max_volts, min_velocity_max_volts,
                        max_velocity_max_volts);
        settings.word("allocation", device.allocation, voice_allocation_words);
        settings.each("voices", device.voices, max_voices);
        settings.table("audio_input", device.audio_input);
        settings.level("input_gain_db", device.input_gain_db, 24.0);
        settings.number("input_time_ms", device.input_time_ms, -20.0, 100.0);
    }

    friend bool operator==(const PitchGateDevice&, const PitchGateDevice&) = default;
};

// What a plugin does on its track.
enum class PluginRole : std::uint8_t {
    effect,     // the track's audio passes through it
    instrument, // it plays a MIDI Track's notes, in the Instrument position
};
inline constexpr std::array<SettingWord<PluginRole>, 2> plugin_role_words{
    {{PluginRole::effect, "effect"}, {PluginRole::instrument, "instrument"}}};

// A Plugin in a track's chain (TRK-1): its Instrument or an audio effect. It
// runs in the shared Sandbox (ADR 0005, PLG-11). The Project names it by format
// and id; where its file is belongs to the user's settings, with the scan
// (PRJ-5).
// Its state is mostly the plugin's own opaque bytes, kept in `state/<id>.bin` in the
// Project folder, not in the document (PRJ-13, PLG-50): the device id names the
// file.
struct PluginDevice {
    DeviceId id{};
    std::string own_name{};
    PluginRole role = PluginRole::effect;
    PluginFormat format = PluginFormat::clap;
    // The format's id for the plugin (reverse-domain for CLAP, the class id
    // as 32 hex digits for VST3).
    std::string plugin_id{};
    // The plugin's name, kept to show if the plugin goes missing (PLG-50).
    std::string name{};
    // Whether it takes part in the chain (TRK-3). A switched-off device passes
    // its input through unchanged and is given no audio to process, but the
    // engine keeps its instance loaded, so switching it on again does not load
    // it again. An Instrument that is off plays nothing: it has no audio input
    // to pass through. Saved only when off (PRJ-3); a file without it reads as on.
    bool enabled = true;
    // What goes into its sidechain input, if it has one (SIDE-1).
    Sidechain sidechain{};
    // Which of its two states it is in (DEV-1), A or B. The states themselves are not in
    // the document (PRJ-13): PluginHost has them.
    bool in_b = false;
    // The parameters the user has chosen for its panel, by the plugin's ids for them, in the
    // user's order (PLG-70); none while nothing is chosen, and the panel lists every one.
    std::vector<std::uint32_t> panel{};
    static constexpr std::size_t max_panel = 4096;

    static constexpr std::string_view kind = "plugin";
    template <typename Self, typename Settings>
    static void describe(Self& device, Settings& settings)
    {
        settings.own_name("own_name", device.own_name);
        settings.word("role", device.role, plugin_role_words);
        settings.word("format", device.format,
                      std::array{SettingWord{PluginFormat::clap,
                                             plugin_format_word(PluginFormat::clap)},
                                 SettingWord{PluginFormat::vst3,
                                             plugin_format_word(PluginFormat::vst3)}});
        settings.name("plugin", device.plugin_id);
        settings.text("name", device.name);
        settings.flag("enabled", device.enabled, true);
        settings.sidechain("sidechain", device.sidechain);
        settings.flag("in_b", device.in_b, false);
        settings.parameters("panel", device.panel, max_panel);
    }

    friend bool operator==(const PluginDevice&, const PluginDevice&) = default;
};

// How a Hardware Device is joined to the gear (HWD-1): by the names of the ports and inputs,
// which are the computer's settings and not the Project's (HWD-11). None sends or brings
// nothing.
struct HardwareCables {
    std::optional<std::string> midi_port{};
    std::uint8_t channel = 1; // to 16
    // Where an effect sends its sound (HWD-4).
    std::optional<std::string> output{};
    std::optional<std::string> input{};

    template <typename Self, typename Settings>
    static void describe(Self& cables, Settings& settings, bool instrument)
    {
        if (instrument) {
            settings.table("midi_port", cables.midi_port);
            settings.whole("channel", cables.channel, 1, 16);
        } else {
            settings.table("output", cables.output);
        }
        settings.table("input", cables.input);
    }
    friend bool operator==(const HardwareCables&, const HardwareCables&) = default;
};

// An effect that comes with Evenflow (FX-1), in a track's chain; or a Hardware Instrument
// (HWD-1), which has its settings, its states and its presets as an effect has.
struct EffectDevice {
    DeviceId id{};
    std::string own_name{};
    EffectKind effect = EffectKind::utility;
    // The value of each of its settings, in the order of its table (effects.hpp).
    std::vector<double> values = effect_type(EffectKind::utility).initial();
    // Whether it takes part in the chain (TRK-3), as for a plugin.
    bool enabled = true;
    // What it listens to, if its effect has a sidechain (SIDE-1): none for one that
    // has not.
    Sidechain sidechain{};
    // Of hardware only.
    HardwareCables cables{};
    // Its two states (DEV-1), A and B, are two sets of `values`. It is in one of them, and
    // these are the other's; empty, as long as it was never in that, for the same.
    bool in_b = false;
    std::vector<double> other{};

    void switch_state()
    {
        if (other.empty()) {
            other = values;
        }
        std::swap(values, other);
        in_b = !in_b;
    }
    void copy_to_other() { other = values; }

    // One with the settings it starts with. `on_return` selects Mix's default
    // where the effect is added off a Return (FX-4).
    [[nodiscard]] static EffectDevice of(EffectKind effect, bool on_return = true)
    {
        return {.effect = effect, .values = effect_type(effect).initial(on_return)};
    }

    static constexpr std::string_view kind = "effect";
    template <typename Self, typename Settings>
    static void describe(Self& device, Settings& settings)
    {
        settings.own_name("own_name", device.own_name);
        settings.effect("effect", device.effect, device.values);
        settings.flag("enabled", device.enabled, true);
        if (effect_type(device.effect).sidechain) {
            settings.sidechain("sidechain", device.sidechain);
        }
        if (effect_type(device.effect).hardware) {
            HardwareCables::describe(device.cables, settings,
                                     effect_type(device.effect).instrument);
        }
        settings.flag("in_b", device.in_b, false);
    }

    friend bool operator==(const EffectDevice&, const EffectDevice&) = default;
};

struct Layer;

// A control of a Stack that is a Modulation Source (MAC-1), and a Destination (MAC-4).
struct Macro {
    // How many a Stack can have, and how many a new one has.
    static constexpr std::size_t max_count = 16;
    static constexpr std::size_t new_count = 8;

    MacroId id{};
    // The number of its tag (MOD-23), 3 in "M3", as a Modulator's.
    int tag = 0;
    // Empty for that of the first Destination mapped to it (MAC-2).
    std::string name{};
    std::optional<Colour> colour{};
    // From 0 to 1, and the value it is reset to.
    double value = 0.0;
    double default_value = 0.0;

    friend bool operator==(const Macro&, const Macro&) = default;
};

// The two kinds of Stack (STK-1).
enum class StackRole : std::uint8_t {
    effect,     // it stands where an audio effect does
    instrument, // it stands where an Instrument does
};
inline constexpr std::array<SettingWord<StackRole>, 2> stack_role_words{
    {{StackRole::effect, "effect"}, {StackRole::instrument, "instrument"}}};

// A Stack (STK-1): Layers side by side, whose outputs are summed (STK-4).
//
// An Effect Stack's Layers each take the sound that reaches it. It stands in a chain
// where an audio effect does, on any track, Group, Return or Main, and holds audio
// effects, further Stacks of them, and on a track that may have them CV devices (STK-3).
//
// An Instrument Stack's Layers each take the notes of the MIDI Track it is on, in whose
// Instrument position it stands. A Layer of it holds what a MIDI Track's chain does, so
// first an Instrument, if it has one, which may be a further Instrument Stack.
//
// Its name, colour and switch are written in the Project document with `describe`, its
// Macros, Modulators and Layers by the document itself.
struct StackDevice {
    DeviceId id{};
    StackRole role = StackRole::effect;
    std::string name = "Effect Stack";
    std::optional<Colour> colour{};
    // Switched off, what reaches it goes on unchanged (TRK-3).
    bool enabled = true;
    // Its Layer Selector (STK-22): a Layer plays while this is in its selector zone.
    static constexpr int max_selector = 127;
    int selector = 0;
    std::vector<Macro> macros{};
    // Those that go with it (STK-30, MOD-17). They count as the track's it is on.
    std::vector<Modulator> modulators{};
    std::vector<Layer> layers; // no initializer: Layer is complete only below

    // An empty one, named by what it is, with the Macros of a new one.
    [[nodiscard]] static StackDevice of(StackRole role);

    static constexpr std::string_view kind = "stack";
    template <typename Self, typename Settings>
    static void describe(Self& device, Settings& settings)
    {
        settings.word("role", device.role, stack_role_words);
        settings.text("name", device.name);
        settings.flag("enabled", device.enabled, true);
        settings.whole("selector", device.selector, 0, max_selector);
    }

    friend bool operator==(const StackDevice&, const StackDevice&) = default;
};

// A Device in a track's chain (TRK-1), of any kind.
using Device = std::variant<PluginDevice, PitchGateDevice, CvLevelDevice, ClockDevice,
                            EffectDevice, StackDevice>;
// What the user calls it (DEV-9), which a Stack always has; empty for what it is.
template <typename Of>
    requires std::same_as<std::remove_const_t<Of>, Device>
[[nodiscard]] auto& own_name_of(Of& device) noexcept
{
    return std::visit(
        [](auto& each) -> auto& {
            if constexpr (requires { each.own_name; }) {
                return each.own_name;
            } else {
                return each.name;
            }
        },
        device);
}
// Whether it is switched on; none for one that has no switch.
[[nodiscard]] inline std::optional<bool> switched_on(const Device& device) noexcept
{
    return std::visit(
        [](const auto& each) -> std::optional<bool> {
            if constexpr (requires { each.enabled; }) {
                return each.enabled;
            } else {
                return std::nullopt;
            }
        },
        device);
}

// The keys, the velocities (STK-20) or the values of the Layer Selector (STK-22) that a
// Layer plays: from the lowest to the highest, both included. Over a fade, inside it, the
// velocity passed on rises from 1, at the zone's end, to the note's own (STK-21); in an
// Effect Stack the level of the sound that goes in rises from silence (STK-24).
struct NoteZone {
    std::uint8_t low = 0;
    std::uint8_t high = MidiNote::max_pitch;
    std::uint8_t fade_low = 0;  // how far up from `low`
    std::uint8_t fade_high = 0; // how far down from `high`

    // `lowest` is that of the whole range: 1 for velocities, else 0.
    [[nodiscard]] constexpr bool valid(std::uint8_t lowest) const noexcept
    {
        return low >= lowest && low <= high && high <= MidiNote::max_pitch
               && fade_low <= high - low && fade_high <= high - low;
    }
    friend bool operator==(const NoteZone&, const NoteZone&) = default;
};

// Which notes go to a Layer of an Instrument Stack: those in both. All, by default.
struct NoteZones {
    static constexpr std::uint8_t lowest_key = 0;
    static constexpr std::uint8_t lowest_velocity = MidiNote::min_velocity;

    NoteZone keys{};
    NoteZone velocities{.low = lowest_velocity};

    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return keys.valid(lowest_key) && velocities.valid(lowest_velocity);
    }
    friend bool operator==(const NoteZones&, const NoteZones&) = default;
};

// One of the parallel chains of a Stack (STK-4), with a strip of its own (STK-10):
// volume, pan, mute and solo with a track's ranges. Its solo silences the other Layers
// of its own Stack only (STK-11); `solo_safe` is never set.
struct Layer {
    LayerId id{};
    std::string name;
    std::optional<Colour> colour{};
    MixerStrip strip{};
    // In an Effect Stack always all notes: it takes none.
    NoteZones zones{};
    // It plays while its Stack's Layer Selector is in this, in either kind of Stack.
    NoteZone selector{};
    // Its chain, in order. Empty, it passes its input through (STK-5): in an Instrument
    // Stack that is silence.
    std::vector<Device> devices{};

    friend bool operator==(const Layer&, const Layer&) = default;
};

// Calls `visit` with each of `devices`, and with each Device in the Layers of a Stack
// among them, to any depth: each Stack before what it holds, in chain order.
template <typename Devices, typename Visit>
void for_each_device(Devices& devices, Visit&& visit)
{
    for (auto& device : devices) {
        visit(device);
        if (auto* const stack = std::get_if<StackDevice>(&device)) {
            for (auto& layer : stack->layers) {
                for_each_device(layer.devices, visit);
            }
        }
    }
}
// Calls `visit` with each Layer of the Stacks among `devices`, to any depth, with the
// Stack that holds it: visit(stack, layer).
template <typename Devices, typename Visit>
void for_each_layer(Devices& devices, Visit&& visit)
{
    for_each_device(devices, [&visit](auto& device) {
        if (auto* const stack = std::get_if<StackDevice>(&device)) {
            for (auto& layer : stack->layers) {
                visit(*stack, layer);
            }
        }
    });
}

// The Device with this id among `devices`, to any depth; null if there is none.
[[nodiscard]] const Device* find_device(const std::vector<Device>& devices,
                                        DeviceId wanted) noexcept;
[[nodiscard]] Device* find_device(std::vector<Device>& devices, DeviceId wanted) noexcept;
// The chain that holds it: `devices` itself or a Layer's, to any depth; null if none.
[[nodiscard]] std::vector<Device>* chain_holding(std::vector<Device>& devices,
                                                 DeviceId wanted) noexcept;
// The Layer with this id in a Stack among `devices`, to any depth, and that Stack; null
// if there is none.
[[nodiscard]] const Layer* find_layer(const std::vector<Device>& devices,
                                      LayerId wanted) noexcept;
[[nodiscard]] Layer* find_layer(std::vector<Device>& devices, LayerId wanted) noexcept;
// The same for a Macro of one of the Stacks there.
[[nodiscard]] const Macro* find_macro(const std::vector<Device>& devices,
                                      MacroId wanted) noexcept;
[[nodiscard]] Macro* find_macro(std::vector<Device>& devices, MacroId wanted) noexcept;
[[nodiscard]] StackDevice* stack_holding(std::vector<Device>& devices,
                                               LayerId wanted) noexcept;

[[nodiscard]] DeviceId id_of(const Device& device) noexcept;
// What the Device listens to (SIDE-1), if it is one that can: a plugin, or an effect
// that comes with Evenflow and has a sidechain. Null for any other.
[[nodiscard]] const Sidechain* sidechain_of(const Device& device) noexcept;
[[nodiscard]] Sidechain* sidechain_of(Device& device) noexcept;
void set_id(Device& device, DeviceId id) noexcept;

// Whether the Device plays a MIDI Track's notes, and so goes in its Instrument
// position (PLG-4, CV-10, STK-1): first in the chain, or in that of a Layer of an
// Instrument Stack, one to each, and never on an Audio Track.
// The Hardware Instrument (HWD-1), but without notes, that the audio input of a pitch and gate
// device is (HWD-2).
[[nodiscard]] EffectDevice audio_input_of(const PitchGateDevice& device);

[[nodiscard]] bool takes_instrument_position(const Device& device) noexcept;
// A MIDI effect (MFX-1), which changes the notes of a MIDI Track on their way to its Instrument
// and has no sound. They stand first in a chain, before the Instrument.
[[nodiscard]] bool is_midi_effect(const Device& device) noexcept;
// Where in this chain its Instrument is, or would be: after the MIDI effects.
[[nodiscard]] std::size_t instrument_place(const std::vector<Device>& devices) noexcept;
// The Instrument there; null without one.
[[nodiscard]] const Device* instrument_in(const std::vector<Device>& devices) noexcept;
[[nodiscard]] bool instrument_position_taken(const std::vector<Device>& devices) noexcept;

// Throws std::invalid_argument, naming the setting, if one of the Device's
// settings is outside its limits.
void check_settings(const Device& device);

// The memory the Device holds beyond its own size, in bytes (PRJ-30).
[[nodiscard]] std::size_t extra_bytes_of(const Device& device) noexcept;

} // namespace evenflow::engine
