// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/effect_picture.hpp>
#include <evenflow/app/plugin_state_copies.hpp>
#include <evenflow/app/preset_use.hpp>
#include <evenflow/engine/built_in_presets.hpp>
#include <evenflow/app/audio_settings.hpp>
#include <evenflow/app/control_model.hpp>
#include <evenflow/app/control_modulation.hpp>
#include <evenflow/app/parameter_panel_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/track_choice.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <limits>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// A CV output of the audio device the user marked (CV-1, CV-2): the name a
// CV level device refers to it by (CV-3) and its span, in volts either way.
struct CvOutputChoice {
    std::string name;
    double span_volts = engine::default_cv_span_volts;
    std::vector<std::string> pitch_tables = {}; // the names of those made for it (TUN-10)
    friend bool operator==(const CvOutputChoice&, const CvOutputChoice&) = default;
};

// What the device offers a track: its CV outputs and its MIDI output ports to
// send to and its MIDI input ports to play from, by name. They are device
// settings, not the Project's (PRJ-5).
struct DevicePorts {
    std::vector<CvOutputChoice> cv = {};
    std::vector<std::string> midi_outputs = {};
    std::vector<std::string> midi_inputs = {};
};

// What the user's device settings offer (CV-1, CV-2, TRK-10, TRK-12): the outputs
// marked as CV, with their spans, and the names of the MIDI ports.
[[nodiscard]] DevicePorts device_ports_of(const AudioSettings& settings);

// A setting of the pitch and gate device (CV-11..CV-14), each with its own
// control (ChainModel::pitch_gate_control()).
enum class PitchGateSetting : std::uint8_t {
    reference_note,
    transpose,
    fine_tune,
    bend_range,
    gate_volts,
    retrigger_ms,
    velocity_max_volts,
};

// The zones of a Layer: of keys and of velocities in an Instrument Stack (STK-20), and of
// its Stack's Layer Selector in either kind (STK-22). And what each is set by: its ends and
// how long its fades are (STK-21).
enum class ZoneKind : std::uint8_t { keys, velocities, selector };
enum class ZonePart : std::uint8_t { low, high, fade_low, fade_high };

// What the chain area of the detail area shows and does (UI-4, TRK-1, TRK-12,
// PLG-4, CV-10, CV-20): the selected track's chain, or Main's (MIX-7), and the
// edits that put devices in it. Without widgets.
//
// The chain shows, in signal order, a MIDI Track's Instrument (a plugin, or
// the pitch and gate device, CV-10) or, when it has none, where it sends its
// notes (TRK-12); then the audio effects (an Audio Track holds nothing else,
// TRK-1, and the pitch and gate device makes no audio for them); then the CV
// level devices (CV-20), which either kind of track takes. Main takes audio
// effects only.
//
// Every edit goes to the Project, which counts as an unsaved change (UI-20),
// and is handed to the engine at once, so it plays from then on (PLG-13). Each
// is a step of the undo history (PRJ-30); the level changes of one drag are
// one. Each returns an empty string, or a message for the user saying why it did
// nothing; none throws. A level's slider moves are handed over at most every
// level_interval (see set_cv_level()).
//
// A picker or a menu can stay open while the selection moves, tracks are
// deleted or another Project is opened. It keeps a Target, the track's id and
// the Project's generation, and the edit looks the track up by them when it is
// made, doing nothing, and saying why, if it is gone.
//
// A plugin that is not installed stays in the Project and is shown as not found
// (PLG-50).
//
// UI thread only. The session, the engine and the catalog must outlive it.
class ChainModel {
public:
    using PortsSource = std::function<DevicePorts()>;

    // `ports` says what the device has now; without it there are no CV outputs
    // and no MIDI ports to choose.
    ChainModel(ProjectSession& session, engine::Engine& engine, const PluginCatalog& catalog,
               PortsSource ports = {});

    // A track, or Main (`main_track`), by identity, in the Project that was open
    // when it was made.
    struct Target {
        std::uint64_t project = 0;
        engine::TrackId track{};
        // The Layer whose chain is shown (UI-32); none for the track's own chain.
        engine::LayerId layer{};
        friend bool operator==(const Target&, const Target&) noexcept = default;
    };

    // The CV output a device sends to.
    struct CvOutputView {
        // As the Project names it; none sends nothing.
        std::optional<std::string> name;
        // False if the audio device has no such CV output now (it was unmarked, or
        // the Project came from another computer): the Project keeps the name.
        bool found = true;
        // Its span, or the default one if there is none.
        double span_volts = engine::default_cv_span_volts;
    };

    // A CV level device on the track.
    struct CvDeviceView {
        engine::DeviceId id{};
        CvOutputView output;
        double level_volts = 0.0;
        bool plays_sound = false;
        // The level is beyond what the output can produce, or the output is
        // asked for more than that with what moves the level and what else
        // goes there (CV-4).
        bool clipping = false;
        // What modulation does to the level (MOD-5, MOD-6); its now is in volts,
        // once the engine has it and the device sends to a CV output there is.
        ControlModulation modulation = {};
        // The control of its level.
        ControlSpec control;
    };

    // A clock output device on the track (CV-30).
    struct ClockView {
        engine::DeviceId id{};
        CvOutputView output;
        int pulses_per_quarter = engine::ClockDevice::default_rate;
        engine::ClockWidthMode width_mode = engine::ClockWidthMode::percent;
        double width_percent = engine::ClockDevice::default_width_percent;
        double width_ms = engine::ClockDevice::default_width_ms;
        // The pulse is beyond what the output can produce (CV-4).
        bool clipping = false;
        // The control of the width in the mode it is in.
        ControlSpec width_control;
        // The optional reset and run outputs (CV-32).
        CvOutputView reset;
        CvOutputView run;
        double reset_width_ms = engine::ClockDevice::default_reset_width_ms;
        // One of the two is beyond what its output can produce (CV-4).
        bool reset_or_run_clipping = false;
    };

    // One voice of the pitch and gate device: where its outputs go.
    struct PitchGateVoiceView {
        CvOutputView pitch;
        CvOutputView gate;
        CvOutputView velocity;
        CvOutputView pressure;
        CvOutputView slide;
        // The pitch table it uses (TUN-10), whether the pitch output has it now, and those
        // there are to choose from.
        std::optional<std::string> table = {};
        bool table_found = true;
        std::vector<std::string> tables = {};
        // Mappings add to its pitch (CV-17); its now is what they add, in
        // semitones, once the engine has played them.
        ControlModulation pitch_modulation = {};
    };

    // The pitch and gate device on a MIDI Track (CV-10).
    struct PitchGateView {
        engine::DeviceId id{};
        // In voice order; never empty.
        std::vector<PitchGateVoiceView> voices;
        engine::VoiceAllocation allocation = engine::VoiceAllocation::rotate;
        // The settings, in the units of their controls (PitchGateSetting).
        double reference_note = engine::PitchGateDevice::default_reference_note;
        double transpose = 0.0;
        double fine_tune_cents = 0.0;
        double bend_range = engine::PitchGateDevice::default_bend_range;
        double gate_volts = engine::PitchGateDevice::default_gate_volts;
        double retrigger_ms = engine::PitchGateDevice::default_retrigger_ms;
        double velocity_max_volts = engine::PitchGateDevice::default_velocity_max_volts;

        [[nodiscard]] double value(PitchGateSetting setting) const noexcept;
    };

    // A setting of an effect that comes with Evenflow (FX-2). Its values are those
    // its control shows (effect_setting_control()).
    struct EffectSettingView {
        using Type = engine::EffectSetting::Type;
        std::string name;
        Type type = Type::number;
        ControlSpec control;
        // What a list is chosen from: its value is the place in here, from 0.
        std::vector<std::string> choices;
        double value = 0.0;
        // Whether modulation can move it (FX-2): Look Ahead cannot.
        bool modulatable = true;
        // What modulation does to it (MOD-5, MOD-6); its now is in the units
        // of `value`, the control's, once the engine has played it.
        ControlModulation modulation = {};
        bool starts_group = false;
    };

    // How many readings the panel keeps: about 4.8 s at the chain view's 5 Hz
    // refresh (CMP-7).
    static constexpr std::size_t dynamics_history_length = 24;

    // Those that turn the sound down and show by how much.
    [[nodiscard]] static bool shows_dynamics(engine::EffectKind kind) noexcept
    {
        return kind == engine::EffectKind::compressor || kind == engine::EffectKind::limiter
               || kind == engine::EffectKind::gate;
    }
    // Those whose curve has a dot where the sound is on it (UI-163).
    [[nodiscard]] static bool shows_level(engine::EffectKind kind) noexcept
    {
        return kind == engine::EffectKind::saturator || kind == engine::EffectKind::distortion;
    }
    // What the panel of one shows (CMP-7, LIM-3): the readings polled from the
    // engine, and the last seconds of reduction (oldest first).
    struct DynamicsReadings {
        double input_db = -std::numeric_limits<double>::infinity();
        double reduction_db = 0.0;
        std::vector<double> history = {};
    };

    // How many frequencies the parametric EQ's picture has, and how many frames
    // of sound its spectrum reads (PEQ-7).
    static constexpr std::size_t eq_picture_points = 160;
    static constexpr std::size_t eq_spectrum_frames = 4096;
    // How far the spectrum falls at each poll while no new sound comes: about
    // 30 dB a second at the chain view's 5 Hz.
    static constexpr double eq_spectrum_fall_db = 6.0;

    // What the parametric EQ's panel draws (PEQ-7): at each of `frequencies`
    // (Hz, 20 Hz to 20 kHz, lowest first), the change each band makes and all of
    // them with the Output gain make, in dB, and how loud the sound going in or
    // coming out is there, in dB of full scale.
    struct ParametricEqPictureView {
        std::vector<double> frequencies = {};
        // A curve for each band; flat for a band that is off.
        std::vector<std::vector<double>> bands = {};
        std::vector<double> sum = {};
        engine::EffectSignal spectrum_of = engine::EffectSignal::output;
        std::vector<double> spectrum = {};
        // The band that is heard alone (PEQ-8), if any.
        std::optional<std::size_t> listening = std::nullopt;
    };

    // The outputs a plugin has after its first (PLG-60): how many, and how many of them
    // no track takes, which are not heard (PLG-62).
    struct OutputsView {
        std::size_t count = 0;
        std::size_t untaken = 0;
        // Each further output by its name, and the first track that takes it; empty if none
        // does.
        struct Output {
            std::string name;
            std::string track;
            friend bool operator==(const Output&, const Output&) = default;
        };
        std::vector<Output> each = {};
    };

    // What a device listens to besides the sound it plays (SIDE-1).
    struct SidechainView {
        // It can listen to something, or has been told to.
        bool shown = false;
        std::optional<engine::TrackId> source;
        std::string track = {}; // the source's name
        engine::TapPoint tap = engine::TapPoint::after_effects;
        double gain = 0.0; // on sidechain_gain_control()
        bool listening = false; // it is heard in place of the device's output (SIDE-4)
        bool late = false;      // by an audio block, as it closes a loop (SIDE-5)
    };

    // How a Hardware Device, or the pitch and gate device's audio input, is joined to the gear
    // (HWD-1, HWD-2).
    struct HardwareView {
        engine::DeviceId id{};
        // Whether it sends to a MIDI port: which, and whether that is there.
        bool sends_midi = false;
        std::optional<std::string> midi_port{};
        int channel = 1;
        // Whether it sends its sound to a hardware output: which one.
        bool sends_sound = false;
        std::optional<std::string> output{};
        std::optional<std::string> input{};
        std::string missing{}; // what is not there (HWD-11); empty if all is
        std::string shared{};  // which of them something else uses too; empty if none
        // How long the way out and in again takes, without the gear (LAT-6); none without an
        // input that is there.
        std::optional<double> trip_ms{};
        // The Outboard whose time counts, and not the Device's own (HWD-10).
        std::optional<std::string> outboard{};
        // Its Gain and its Time, by number.
        std::vector<EffectSettingView> settings{};
        bool measures = false; // now
        // What there is to choose from.
        std::vector<std::string> midi_ports{};
        std::vector<std::string> inputs{};
        std::vector<std::string> outputs{};
        std::vector<std::string> output_users{}; // of each: empty for one that is free (HWD-5)
    };

    // An audio effect on the track: a plugin, or one that comes with Evenflow.
    using MidiNotesView = engine::MidiEffectNotes;
    // Which of a built-in effect's settings its card shows as controls, as those are set: not
    // those that do nothing now, nor what its picture shows.
    [[nodiscard]] static std::vector<std::size_t>
    settings_shown(engine::EffectKind kind, const std::vector<EffectSettingView>& settings);

    struct EffectView {
        engine::DeviceId id{};
        InstrumentStatus status;
        // Switched on (TRK-3). Off, it passes the track's audio through.
        bool enabled = true;
        // It comes with Evenflow: `status` is its name, and it has these settings,
        // where a plugin has parameters and an editor.
        bool built_in = false;
        engine::EffectKind kind = engine::EffectKind::utility;
        std::vector<EffectSettingView> settings = {};
        OutputsView outputs = {}; // a plugin's
        SidechainView sidechain = {};
        // For the compressor, the limiter and the gate: its last readings and their history.
        // For the saturator and the distortion only how loud the sound comes in.
        std::optional<DynamicsReadings> dynamics = std::nullopt;
        // For a parametric EQ: its picture.
        std::optional<ParametricEqPictureView> parametric_eq = std::nullopt;
        // A Stack (STK-1): `status` is its name, and these are its Layers.
        bool stack = false;
        std::vector<engine::LayerId> layers = {};
        // In its state B, not A (DEV-1).
        bool in_b = false;
        std::optional<HardwareView> hardware = std::nullopt; // of a Hardware Effect
        // Of a MIDI effect: the notes that go through it (UI-162).
        std::optional<MidiNotesView> notes = std::nullopt;
    };

    // One Layer of the Stack shown, with its strip (STK-10).
    struct LayerView {
        engine::LayerId id{};
        std::string name;
        std::optional<engine::Colour> colour;
        double volume_db = 0.0;
        double pan = 0.0;
        bool mute = false;
        bool solo = false;
        // Its chain is the one shown.
        bool shown = false;
        engine::NoteZones zones{};
        engine::NoteZone selector_zone{};
        ControlModulation volume_modulation;
        ControlModulation pan_modulation;
        ControlModulation mute_modulation;
    };

    // The Stack that holds the Layer shown (UI-32).
    struct StackView {
        engine::DeviceId id{};
        std::string name;
        std::vector<LayerView> layers;
        // An Instrument Stack's Layers have zones of notes (STK-20).
        bool has_note_zones = false;
        // Its Layer Selector (STK-22).
        int selector = 0;
        ControlModulation selector_modulation;
    };

    // A step of the path to the chain shown: the track, then each Stack with the
    // Layer of it that leads on. Showing `layer` (none for the track) goes back there.
    struct PathStep {
        std::string name; // both, for a Stack: "Effect Stack: Layer 1"
        engine::LayerId layer{};
        std::string stack = {}; // empty for the track
        std::string layer_name = {};
    };

    // What a MIDI Track plays live, and when (TRK-10, TRK-11).
    struct MidiInputView {
        // A MIDI Track has it; an Audio Track does not.
        bool shown = false;
        engine::MidiInputSource source;
        // False if the track names a port the device does not have now.
        bool port_found = true;
        // The name of the track it takes its notes from, if it does (TRK-26).
        std::string track;
        // What holds it back while it is played live (held_back_text()).
        std::string waits;
        // Whether its recordings lie where they were heard (REC-13).
        bool as_heard = false;
    };

    // Where a MIDI Track sends its notes (TRK-12).
    struct MidiOutputView {
        // A MIDI Track has it; an Audio Track does not.
        bool shown = false;
        // False while the track has an Instrument, which plays the notes
        // instead; the choice is kept for when it goes.
        bool in_use = false;
        std::optional<engine::MidiOutputTarget> target;
        // False if the track names a port the device does not have now.
        bool port_found = true;
        // The name of the track whose Instrument it plays, if it does (TRK-26).
        std::string track;
    };

    struct View {
        // False when neither a track nor Main is selected: there is no chain to
        // show.
        bool shown = false;
        Target target;
        std::string track_name;
        // A Group's chain takes what an Audio Track's does (GRP-3).
        bool is_group = false;
        bool is_return = false;
        bool is_midi = false;
        // The chain has an Instrument position: a MIDI Track's own (TRK-1), and that of a
        // Layer of an Instrument Stack (STK-1).
        bool takes_instrument = false;
        // The Instrument on the track, if it has one, and its plugin id (the
        // picker ticks it).
        std::optional<InstrumentStatus> instrument;
        std::string instrument_id;
        // The Instrument's device id, which names it to the engine (the
        // parameter panel, PLG-20); meaningful only when there is one.
        engine::DeviceId instrument_device{};
        // Switched on (TRK-3). Off, the Instrument plays nothing.
        bool instrument_enabled = true;
        bool instrument_in_b = false; // DEV-1
        OutputsView instrument_outputs;
        SidechainView instrument_sidechain;
        // The pitch and gate device, which takes the Instrument's place: when
        // it is there, `instrument` is empty (CV-10).
        std::optional<PitchGateView> pitch_gate;
        // Or an Instrument Stack does (STK-1).
        std::optional<EffectView> instrument_stack;
        // The cables of the Instrument: of a Hardware Instrument, which is in `instrument`
        // too, or of the pitch and gate device.
        std::optional<HardwareView> hardware;

        MidiInputView midi_input;
        MidiOutputView midi_output;
        // Audio effects follow the Instrument on a MIDI Track, so one with no
        // Instrument takes none (TRK-1); an Audio Track always does.
        bool takes_effects = false;
        // The first `midi_effects` of them are MIDI effects, which stand before the Instrument
        // (MFX-1) and are there where one can be.
        std::vector<EffectView> effects;
        std::size_t midi_effects = 0;
        // Inside a Stack: the way back out, and the Stack whose Layer's chain is
        // shown in place of the track's (UI-32). The path is empty for the track's
        // own chain.
        std::vector<PathStep> path;
        std::optional<StackView> stack;
        // Any track takes CV level devices and clocks; Main does not.
        bool takes_cv_devices = false;
        std::vector<CvDeviceView> cv_devices;
        std::vector<ClockView> clock_devices;
        // The Devices selected, neighbours in the chain, in its order: Stack These takes
        // them (STK-2).
        std::vector<engine::DeviceId> selected;

        // What the device offers, for the menus.
        std::vector<CvOutputChoice> cv_outputs;
        std::vector<std::string> midi_output_ports;
        std::vector<std::string> midi_input_ports;
    };

    // The chain of the selected track, or of Main: of the clip's or Slot's
    // track too, while there is no editor for the clip itself.
    [[nodiscard]] View view() const;

    // ---- Instrument (TRK-1, PLG-4) ------------------------------------------

    // Each is for the chain shown: the track's, or that of a Layer of an Instrument Stack.
    // Puts the instrument in it, replacing what is in the Instrument position.
    std::string choose_instrument(const Target& target, const InstrumentChoice& choice);
    // Takes its Instrument away.
    std::string remove_instrument(const Target& target);

    // ---- Hardware Devices (HWD-1..HWD-12) -- --------------------------------

    // Puts one in the Instrument position, to the first MIDI port there is and from no input.
    std::string choose_hardware_instrument(const Target& target);
    // Has a Hardware Device send to a MIDI port, or to none, on a channel from 1.
    std::string set_hardware_port(const Target& target, engine::DeviceId device,
                                  const std::optional<std::string>& port);
    std::string set_hardware_channel(const Target& target, engine::DeviceId device, int channel);
    // The input its sound comes back on, or none; that of the pitch and gate device too.
    std::string set_hardware_input(const Target& target, engine::DeviceId device,
                                   const std::optional<std::string>& input);
    // The hardware output that a Hardware Effect sends to, or none; not one that something else
    // uses (HWD-5).
    std::string set_hardware_output(const Target& target, engine::DeviceId device,
                                    const std::optional<std::string>& output);
    // How loud it sent and the gear answered since the last call (UI-151).
    [[nodiscard]] engine::GearLevels gear_levels(engine::DeviceId device);
    // Plays one note, or a click, and listens to how long the gear takes to answer (HWD-8), which becomes its
    // Time, as one step; or a message why not.
    std::string measure_time(const Target& target, engine::DeviceId device);
    // To be called now and then: what to tell once that is done, or nothing.
    [[nodiscard]] std::optional<std::string> poll_measured();

    // ---- Pitch and gate device (CV-10..CV-14) -------------------------------

    // Puts the pitch and gate device in the Instrument position of the chain shown,
    // in place of the Instrument there, pitch to the first CV output there is
    // and the gate to the second; velocity is sent nowhere until it is chosen.
    std::string choose_pitch_gate_device(const Target& target);
    // Takes the device away.
    std::string remove_pitch_gate_device(const Target& target);
    // Sends voice `voice`'s (from 0) `which` output, such as
    // &PitchGateVoiceOutputs::gate, to the CV output `output`, or to none.
    using PitchGateOutput = std::optional<std::string> engine::PitchGateVoiceOutputs::*;
    std::string set_pitch_gate_output(const Target& target, std::size_t voice,
                                      PitchGateOutput which,
                                      const std::optional<std::string>& output);
    // Has a voice use a pitch table of its pitch output, or none (TUN-10).
    std::string set_pitch_table(const Target& target, std::size_t voice,
                                const std::optional<std::string>& table)
    {
        return set_pitch_tables(target, {{voice, table}});
    }
    // The same for several, in one step.
    using VoiceTable = std::pair<std::size_t, std::optional<std::string>>;
    std::string set_pitch_tables(const Target& target, const std::vector<VoiceTable>& tables);
    // The voices of the Project that use this table of the output name it as it is called now.
    std::string follow_pitch_table(const std::string& output, const std::string& from,
                                   const std::string& to);
    // The device itself as the Project has it, for the tuner (TUN-1); none once it is gone.
    [[nodiscard]] std::optional<engine::PitchGateDevice> pitch_gate(const Target& target) const;
    // Gives the device this many voices, 1 to 16 (CV-10). Voices added send
    // nothing until their outputs are chosen; fewer takes the last ones away.
    std::string set_pitch_gate_voices(const Target& target, std::size_t count);
    // Which voice plays a new note (CV-15).
    std::string set_voice_allocation(const Target& target, engine::VoiceAllocation allocation);
    // A setting, as its slider moves: a value beyond the control's range is held
    // to it and a whole-number setting rounds, as the slider does. The Project
    // has it at once; the engine is given it at most every level_interval (see
    // set_cv_level()).
    std::string set_pitch_gate_setting(const Target& target, PitchGateSetting setting,
                                       double value, Gesture gesture = {});
    // The control of a setting: its range, default and unit (UI-21).
    [[nodiscard]] static ControlSpec pitch_gate_control(PitchGateSetting setting);

    // ---- Audio effects (TRK-1, PLG-4, FX-1) ---------------------------------

    // Adds a plugin, or an effect that comes with Evenflow, at the end of the
    // track's chain.
    std::string add_effect(const Target& target, const EffectChoice& choice);
    std::string add_effect(const Target& target, engine::EffectKind kind);
    // Sets the setting at this place of an effect that comes with Evenflow, as
    // its control shows it, held to what the control covers; a switch or a list
    // goes to the nearest choice. Heard at once, so a drag needs no interval.
    // Taken over while a Range mapping drives it (MOD-24).
    std::string set_effect_setting(const Target& target, engine::DeviceId device,
                                   std::size_t setting, double value, Gesture gesture = {});
    // The control of a setting: its range, default and unit (UI-21), and how its
    // values stand for the document's: the lowest of a level is silence.
    [[nodiscard]] static ControlSpec effect_setting_control(const engine::EffectSetting& setting);
    [[nodiscard]] static double control_from_effect_setting(const engine::EffectSetting& setting,
                                                            double value) noexcept;
    [[nodiscard]] static double effect_setting_from_control(const engine::EffectSetting& setting,
                                                            double value) noexcept;
    // Moves a band of a parametric EQ on its picture (PEQ-7): its frequency, gain
    // and Q, in the effect's units, each held to what its control covers, and
    // switches it on. A band that has no gain keeps the one it has. The moves of
    // one drag, passed with its Gesture, are one undo step. One that is not given
    // stays as it is; one that a Range mapping drives is taken over (MOD-24).
    std::string set_band(const Target& target, engine::DeviceId device, std::size_t band,
                         std::optional<double> frequency, std::optional<double> gain,
                         std::optional<double> q, Gesture gesture = {});
    // Whether the parametric EQ's spectrum shows the sound going in or coming out.
    // A choice of the panel's, not of the Project: no undo step.
    std::string show_spectrum_of(const Target& target, engine::DeviceId device,
                                 engine::EffectSignal where);
    // Plays just what this band of the parametric EQ works on, or, with none, all
    // the sound again (PEQ-8): for one band at a time, and no undo step.
    std::string listen_to_band(const Target& target, engine::DeviceId device,
                               std::optional<std::size_t> band);
    std::string remove_effect(const Target& target, engine::DeviceId device);
    // Moves the effect to position `index` of the track's effects (TRK-2);
    // an index past the end is the end. Playing audio goes on while it moves.
    std::string move_effect(const Target& target, engine::DeviceId device, std::size_t index);

    // ---- Stacks (STK-1, STK-2, STK-3, STK-5, STK-10, STK-11, UI-32) ----------

    // Adds an Effect Stack with one empty Layer at the end of the chain shown, and
    // shows that Layer's chain.
    std::string add_effect_stack(const Target& target);
    // Puts an Instrument Stack with one empty Layer in the Instrument position of the
    // chain shown, replacing what is there, and shows that Layer's chain.
    std::string add_instrument_stack(const Target& target);
    // Takes away the Instrument Stack in the Instrument position, with its Layers.
    std::string remove_instrument_stack(const Target& target);
    // Selects this Device of the chain shown alone, or with `extend` all from the one last
    // selected alone to this. Selecting the only one selected lets it go. Not an edit.
    void select_device(engine::DeviceId device, bool extend);
    // Turns the Devices selected into a Stack with one Layer that holds them (STK-2).
    std::string stack_selected(const Target& target);
    // Puts what a Stack with one Layer holds in its place (STK-2).
    std::string unstack(const Target& target, engine::DeviceId stack);
    // Puts a copy of the Effect Stack after it (STK-30, STK-31).
    std::string duplicate_stack(const Target& target, engine::DeviceId stack);
    // What the user calls it (DEV-9), or none; and giving it another name, or none again. A
    // Stack always has one.
    [[nodiscard]] std::string own_name(engine::DeviceId device) const;
    std::string rename_device(const Target& target, engine::DeviceId device,
                              const std::string& name);
    // Moves a Device of any track to the end of the target's chain, with all that is mapped
    // to it (TRK-40). An Instrument takes the place of the one there.
    std::string move_device(engine::DeviceId device, const Target& to);
    // Why it cannot go there; empty if it can.
    [[nodiscard]] std::string move_refused(engine::DeviceId device, const Target& to) const;
    // The other chains that take it, those of the Layers of Stacks too, and what they are
    // called: "Bass", "Bass, Effect Stack: Layer 1".
    struct Elsewhere {
        Target target;
        std::string name;
    };
    [[nodiscard]] std::vector<Elsewhere> elsewhere_for(engine::DeviceId device) const;
    // Puts copies of the Devices selected after them, and selects those (PRJ-42).
    std::string duplicate_selected(const Target& target);
    // Takes the Devices selected away, as one undo step.
    std::string remove_selected(const Target& target);
    // Puts copies of neighbouring Devices of `from`, the Project as it was, after those
    // selected, or else at the end, and selects them. An Instrument takes the place of the
    // one there.
    std::string paste_devices(const Target& target, const engine::Project& from,
                              const std::vector<engine::DeviceId>& devices,
                              const PluginStateOf& state_of);
    // Puts a copy of a Layer of `from` after the one shown, and shows it.
    std::string paste_layer(const Target& target, const engine::Project& from,
                            engine::LayerId layer, const PluginStateOf& state_of);
    // Shows the chain of this Layer of the selected track, or the track's own with
    // none. Not an edit: it is not undone.
    void show_layer(engine::LayerId layer) noexcept { shown_layer_ = layer; }
    // Shows the chain that holds this Device of the selected track, whatever Stacks it is
    // in, and selects it.
    void go_to(engine::DeviceId device);
    // Adds an empty Layer to the Stack, and shows it.
    std::string add_layer(const Target& target, engine::DeviceId stack);
    std::string remove_layer(const Target& target, engine::LayerId layer);
    std::string duplicate_layer(const Target& target, engine::LayerId layer);
    std::string move_layer(const Target& target, engine::LayerId layer, std::size_t index);
    std::string rename_layer(const Target& target, engine::LayerId layer, const std::string& name);
    std::string set_layer_colour(const Target& target, engine::LayerId layer,
                                 std::optional<engine::Colour> colour);
    // Its strip: volume in dB, pan from -1 to 1, mute and solo (STK-10, STK-11).
    std::string set_layer_volume(const Target& target, engine::LayerId layer, double db,
                                 Gesture gesture = {});
    std::string set_layer_pan(const Target& target, engine::LayerId layer, double pan,
                              Gesture gesture = {});
    std::string set_layer_mute(const Target& target, engine::LayerId layer, bool mute);
    std::string set_layer_solo(const Target& target, engine::LayerId layer, bool solo);
    // The Layer Selector of a Stack (STK-22), and Spread selector zones (STK-26).
    [[nodiscard]] static ControlSpec selector_control();
    std::string set_layer_selector(const Target& target, engine::DeviceId stack, double value,
                                   Gesture gesture = {});
    std::string spread_selector_zones(const Target& target, engine::DeviceId stack);
    // The Stacks on the way to the Layer whose chain is shown, the outermost first; none
    // where a track's own chain is.
    [[nodiscard]] std::vector<engine::DeviceId> open_stacks() const;
    // A zone that a Layer plays (STK-20 to STK-22, UI-33).
    [[nodiscard]] static ControlSpec zone_control(ZoneKind kind, ZonePart part);
    [[nodiscard]] static const engine::NoteZone& zone_of(const LayerView& layer,
                                                         ZoneKind kind) noexcept;
    [[nodiscard]] static double zone_value(const engine::NoteZone& zone, ZonePart part) noexcept;
    // `zone` with this part of it at `value`, or as near as goes: an end stops at the other
    // one, and the fades are cut to what fits between them.
    [[nodiscard]] static engine::NoteZone with_zone_part(engine::NoteZone zone, ZoneKind kind,
                                                         ZonePart part, double value) noexcept;
    std::string set_layer_zone(const Target& target, engine::LayerId layer, ZoneKind kind,
                               const engine::NoteZone& zone, Gesture gesture = {});
    // What the picture on an effect's card shows (FX-8); it is worked out anew when a setting
    // or the tempo has changed. Empty for an effect that is gone.
    [[nodiscard]] const EffectPicture& picture_of(const Target& target, engine::DeviceId device) const;
    // What the Device puts out now.
    [[nodiscard]] engine::LevelReading device_level(engine::DeviceId device) const;
    // What the Layer's meter reads now.
    [[nodiscard]] engine::LevelReading layer_level(engine::LayerId layer) const;

    // ---- Switching a device off (TRK-3) -------------------------------------

    // Switches the track's Instrument or effect on or off. A device that is
    // off passes the track's audio through unchanged and is given none to
    // process, but stays loaded; an Instrument that is off plays nothing.
    // Switching a device to the state it is in does nothing.
    std::string set_device_enabled(const Target& target, engine::DeviceId device, bool enabled);

    // ---- Presets (DEV-3, DEV-6) ----------------------------------------------

    // What a device added from now on starts with, if there is a default for its kind.
    void set_default_presets(DefaultPreset presets) { default_preset_ = std::move(presets); }
    // Adds the device of a preset at the end of the chain; an Instrument takes the place of
    // the one there.
    std::string add_preset(const Target& target, const engine::Preset& preset);
    // Adds an effect as one of the presets that come with it (DEV-7) has it.
    std::string add_built_in_preset(const Target& target, engine::EffectKind kind,
                                    const engine::BuiltInPreset& preset);

    // ---- States A and B (DEV-1) ---------------------------------------------

    // Takes a built-in effect or a plugin from the one of its two states that it is in to
    // the other. A plugin plays on in the one until the other has loaded.
    std::string switch_state(const Target& target, engine::DeviceId device);
    // Makes the other state the same as this one.
    std::string copy_to_other_state(const Target& target, engine::DeviceId device);

    // ---- A plugin's further outputs (PLG-61) --------------------------------

    // Adds an Audio Track for each further output of the plugin that no track takes,
    // named after it, after the plugin's track and in the same Group: one undo step.
    // A message if there is none, or on Main, where each would close a loop.
    std::string add_output_tracks(const Target& target, engine::DeviceId device);
    // How many it has, and how many no track takes, as they are now.
    [[nodiscard]] OutputsView outputs_of(engine::DeviceId device) const;

    // ---- Sidechains (SIDE-1..5) ---------------------------------------------

    // Makes the plugin listen to this track, or, with none, to nothing but what it plays.
    std::string set_sidechain_source(const Target& target, engine::DeviceId device,
                                     std::optional<engine::TrackId> source);
    // The tracks it can listen to.
    [[nodiscard]] std::vector<TrackChoice> sidechain_tracks() const;
    std::string set_sidechain_tap(const Target& target, engine::DeviceId device,
                                  engine::TapPoint tap);
    // As its slider moves; the bottom of the control is silence.
    std::string set_sidechain_gain(const Target& target, engine::DeviceId device, double value,
                                   Gesture gesture = {});
    [[nodiscard]] static ControlSpec sidechain_gain_control();
    // Plays what the plugin listens to in place of its output, or no longer: for one
    // device at a time, and no undo step (SIDE-4).
    std::string listen_to_sidechain(const Target& target, engine::DeviceId device, bool listen);

    // ---- Reloading a plugin that crashed (PLG-12) ---------------------------

    // Loads the Instrument or effect again, with its state from the last save or
    // autosave. The others of its Sandbox stay crashed until they are reloaded
    // too, so the one to blame can be found. No edit: it makes no undo step.
    std::string reload_plugin(const Target& target, engine::DeviceId device);

    // ---- CV level devices (CV-20, CV-21) ------------------------------------

    // Adds a device after the others, sending 0 V to the first CV output there
    // is, or to none if the device has none.
    std::string add_cv_level_device(const Target& target);
    std::string remove_cv_level_device(const Target& target, engine::DeviceId device);
    // Sends the device to the CV output `output`, or to none.
    std::string set_cv_output(const Target& target, engine::DeviceId device,
                              const std::optional<std::string>& output);
    // The level, in volts, as its slider moves. The Project has it at once; the
    // engine is given it at most every level_interval, because each change
    // compiles the Project. Taken over while a Range mapping drives it (MOD-24).
    std::string set_cv_level(const Target& target, engine::DeviceId device, double volts,
                             Gesture gesture = {});
    static constexpr std::chrono::milliseconds level_interval{50};
    // Whether the track's sound goes out there as a voltage, and not into the mix (REC-42).
    std::string set_plays_sound(const Target& target, engine::DeviceId device, bool plays);

    // How far the CV output reaches, as the device has it now: the default span
    // without it.
    [[nodiscard]] double cv_span_volts(const std::optional<std::string>& output) const
    {
        return output_among(ports(), output).span_volts;
    }

    // The level control of a device sending to an output with this span: from
    // minus to plus the span, in volts, 0 V by default (UI-21).
    [[nodiscard]] static ControlSpec cv_level_control(double span_volts);

    // ---- Clock output devices (CV-30..CV-32) --------------------------------

    // Adds a device after the others, 4 pulses per quarter note at 50 % width,
    // to the first CV output there is, or to none if the device has none.
    std::string add_clock_device(const Target& target);
    std::string remove_clock_device(const Target& target, engine::DeviceId device);
    // Sends the clock, reset or run output (`which`) to the CV output `output`, or
    // to none.
    using ClockOutput = std::optional<std::string> engine::ClockDevice::*;
    std::string set_clock_output(const Target& target, engine::DeviceId device, ClockOutput which,
                                 const std::optional<std::string>& output);
    // One of engine::ClockDevice::rates; anything else is refused.
    std::string set_clock_rate(const Target& target, engine::DeviceId device,
                               int pulses_per_quarter);
    // Switches the width between a share of the period and a fixed time; each
    // keeps its own value.
    std::string set_clock_width_mode(const Target& target, engine::DeviceId device,
                                     engine::ClockWidthMode mode);
    // The width in the mode the device is in, as its slider moves: a value
    // beyond the control's range is held to it. Handed over as set_cv_level().
    std::string set_clock_width(const Target& target, engine::DeviceId device, double value,
                                Gesture gesture = {});
    // The width control of a mode: its range, default and unit (UI-21).
    [[nodiscard]] static ControlSpec clock_width_control(engine::ClockWidthMode mode);
    // The width of the reset pulse in milliseconds, as its slider moves (CV-32).
    std::string set_clock_reset_width(const Target& target, engine::DeviceId device, double value,
                                      Gesture gesture = {});
    [[nodiscard]] static ControlSpec clock_reset_width_control();

    // ---- MIDI input (TRK-10, TRK-11) ----------------------------------------

    // Makes a MIDI Track play what comes in on the device's MIDI input port
    // `port`, or, with none, on all of them.
    std::string set_midi_input_port(const Target& target, const std::optional<std::string>& port);
    // The channel it listens to, 1 to 16, or, with none, all of them.
    std::string set_midi_input_channel(const Target& target, std::optional<int> channel);
    // Makes it play the notes of another MIDI Track instead (TRK-26), and the tracks it
    // could take them from.
    std::string set_midi_input_track(const Target& target, engine::TrackId from);
    [[nodiscard]] std::vector<TrackChoice> midi_input_tracks(const Target& target) const;
    // When it is heard: while the track is selected, always or never.
    // Whether another track's notes are taken before its MIDI effects (MFX-6).
    std::string set_midi_input_before_effects(const Target& target, bool before);
    std::string set_midi_monitor(const Target& target, engine::InputMonitor monitor);
    std::string set_placed_as_heard(const Target& target, bool as_heard);

    // ---- MIDI output (TRK-12) -----------------------------------------------

    // Sends a MIDI Track's notes to the device's MIDI output port `port` (on
    // the channel it has, or the first), or, with none, nowhere.
    std::string set_midi_port(const Target& target, const std::optional<std::string>& port);
    // Sends them to the Instrument of another MIDI Track instead (TRK-26), and the
    // tracks that have one, or that it sends to now.
    std::string set_midi_output_track(const Target& target, engine::TrackId to);
    // Has the notes go out as MPE, or on the one channel (MPE-9). To a port only.
    std::string set_midi_output_mpe(const Target& target, std::optional<engine::MpeOutput> mpe);
    [[nodiscard]] std::vector<TrackChoice> midi_output_tracks(const Target& target) const;
    // The channel, 1 to 16, of a track that has a port or a track to send to.
    std::string set_midi_channel(const Target& target, int channel);

private:
    // The track, or null if the Project is not the one the target is from or
    // the track is gone.
    [[nodiscard]] const engine::Track* find(const Target& target) const;
    // What a menu offers now.
    [[nodiscard]] DevicePorts ports() const;
    // The output of that name, whether it is there and how far it reaches.
    [[nodiscard]] static CvOutputView output_among(const DevicePorts& available,
                                                   const std::optional<std::string>& name);
    [[nodiscard]] InstrumentStatus status_of(const engine::PluginDevice& device,
                                             const std::vector<engine::DeviceId>& missing,
                                             const std::vector<engine::DeviceId>& loading,
                                             const std::vector<engine::DeviceId>& crashed) const;

    [[nodiscard]] SidechainView sidechain_of(const engine::PluginDevice& device) const;
    [[nodiscard]] SidechainView sidechain_of(engine::DeviceId device,
                                             const engine::Sidechain& sidechain,
                                             bool shown) const;
    // The further outputs of a plugin that no track takes.
    [[nodiscard]] std::vector<engine::PluginOutput> untaken_outputs(engine::DeviceId device) const;
    [[nodiscard]] EffectView view_of(const engine::EffectDevice& effect) const;
    [[nodiscard]] DynamicsReadings poll_dynamics(const engine::EffectDevice& effect) const;
    [[nodiscard]] ParametricEqPictureView
    picture_of_parametric_eq(const engine::EffectDevice& effect) const;

    // ProjectEditor::edit() on the track, if it is still there; what throws
    // becomes a message.
    template <class Make>
    std::string edit(const Target& target, EditName name, Make&& make, Gesture gesture = {},
                     Delivery delivery = {});
    // Edits the track's Device of this kind: `change` is given a copy to change
    // and returns a message if it will not. Without the device, `gone` is said.
    static constexpr const char* device_gone = "That device is no longer in the chain.";
    template <class Kind, class Change>
    std::string change_device(const Target& target, engine::DeviceId device, EditName name,
                              Change&& change, const char* gone = device_gone,
                              Gesture gesture = {}, Delivery delivery = {});
    // Edits the sidechain of the track's plugin or effect `device`, as change_device().
    template <class Change>
    std::string change_sidechain(const Target& target, engine::DeviceId device, EditName name,
                                 Change&& change, Gesture gesture = {}, Delivery delivery = {});
    template <class Kind>
    std::string remove_device(const Target& target, engine::DeviceId device, EditName name,
                              const char* gone = device_gone);
    // Edits what a MIDI Track plays live: `change` is given a copy to change and
    // returns a message if it will not.
    template <class Change>
    std::string change_midi_input(const Target& target, EditName name, Change&& change);
    // Sets a device's output to `chosen`, if it is one of the audio device's or
    // none; a message if it is not.
    std::string send_to(std::optional<std::string>& output,
                        const std::optional<std::string>& chosen) const;
    // The audio device's CV output at `index`, or none if it has fewer.
    [[nodiscard]] std::optional<std::string> cv_output(std::size_t index) const;
    // Puts `device` at the end of the chain the target shows; its id.
    // It starts with the user's default, if there is one, unless it is `as_given`.
    engine::DeviceId add_to_chain(const Target& target, engine::Device device,
                                  bool as_given = false);
    void show_first_layer(engine::TrackId track, engine::DeviceId stack);
    // Changes the Layer's strip, as change_device() does a Device.
    template <class Change>
    std::string change_layer_strip(const Target& target, engine::LayerId layer, EditName name,
                                   Change&& change, Gesture gesture = {});
    // The chain the target shows, the track's or a Layer's, and what is in its Instrument
    // position: null if nothing is.
    [[nodiscard]] static const std::vector<engine::Device>& chain_of(const engine::Track& track,
                                                                     engine::LayerId layer);
    [[nodiscard]] static const engine::Device* instrument_of(const engine::Track& track,
                                                             engine::LayerId layer);
    // Why the target's chain takes no Instrument; empty if it does.
    [[nodiscard]] static std::string instrument_refused(const engine::Track& track,
                                                        engine::LayerId layer);
    [[nodiscard]] static std::string midi_effects_refused(const engine::Track& track,
                                                          engine::LayerId layer);
    // Those from one end of the selection to the other, if both are in the chain.
    [[nodiscard]] std::vector<engine::DeviceId>
    selected_in(const std::vector<engine::Device>& chain) const;
    // The pitch and gate device of the chain shown, or an id no device has.
    [[nodiscard]] engine::DeviceId pitch_gate_of(const Target& target) const;

    struct ReadingHistory {
        engine::DeviceId id{};
        std::array<double, dynamics_history_length> values{};
        std::size_t next = 0;
    };
    mutable std::vector<ReadingHistory> reading_histories_;

    // The settings of an effect as its card shows them.
    [[nodiscard]] std::vector<EffectSettingView>
    settings_of(const engine::EffectDevice& effect) const;
    [[nodiscard]] HardwareView hardware_of(const engine::Device& device) const;
    // The Device whose Time is measured, if one is.
    std::optional<std::pair<Target, engine::DeviceId>> measured_;

    // What a parametric EQ's spectrum shows, and what it last read.
    struct ShownSpectrum {
        engine::DeviceId id{};
        engine::EffectSignal of = engine::EffectSignal::output;
        std::uint64_t written = 0;
        std::vector<double> levels = {};
    };
    mutable std::vector<ShownSpectrum> spectra_;
    struct ShownPicture {
        std::vector<double> values;
        engine::Tempo tempo;
        EffectPicture picture;
    };
    mutable std::map<engine::DeviceId, ShownPicture> pictures_;
    // The band heard alone, if any.
    engine::DeviceId band_device_{};
    std::optional<std::size_t> band_listened_;

    // Within an edit: pastes them after `after`, with their plugins' states, and selects
    // them.
    std::string put_copies(const Target& target, const engine::Project& from,
                           const std::vector<engine::DeviceId>& devices,
                           std::optional<engine::DeviceId> after, const PluginStateOf& state_of);
    DefaultPreset default_preset_;
    // The Layer whose chain is shown, if it is still in the selected track.
    engine::LayerId shown_layer_{};
    // The first and the last Device selected, in either order; ids no device has if none.
    engine::DeviceId selected_from_{};
    engine::DeviceId selected_to_{};

    ProjectSession& session_;
    engine::Engine& engine_;
    const PluginCatalog& catalog_;
    PortsSource ports_;
};

} // namespace evenflow::app
