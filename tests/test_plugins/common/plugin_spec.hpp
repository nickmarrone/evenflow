// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What each test plugin is called and what parameters it has. Shared by the CLAP
// and VST3 builds, which compile one source file per format once per plugin and
// pick the plugin with EVENFLOW_TEST_PLUGIN_KIND, so the two formats always agree.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace evenflow::test_plugins {

enum class Kind
{
    recorder_instrument,  // takes notes, makes sound, records everything it receives
    recorder_effect,      // passes audio through a gain, records everything it receives
    crash,                // an instrument that crashes on command
    latent_effect,        // passes audio through a gain, late by the latency it reports
    several_outputs,      // an instrument that plays the same on three outputs (TEST-8)
    sidechain,            // takes its sidechain away from what it plays, late like latent_effect
};

// Parameter ids are the same in every plugin and format. A plugin publishes the
// subset listed in its spec.
inline constexpr std::uint32_t param_gain = 0;        // continuous, dB
inline constexpr std::uint32_t param_tone = 1;        // continuous, recorded but unused
inline constexpr std::uint32_t param_mode = 2;        // stepped, 4 choices, recorded but unused
inline constexpr std::uint32_t param_crash = 3;       // stepped, 2 choices: >= 0.5 crashes
inline constexpr std::uint32_t param_crash_mode = 4;  // stepped, 2 choices: how it crashes
inline constexpr std::uint32_t param_hidden = 5;      // continuous, marked hidden (PLG-20)
inline constexpr std::uint32_t param_meter = 6;       // continuous, marked read-only (PLG-20)
inline constexpr std::uint32_t param_latency = 7;     // stepped, frames: what the latent effect delays by
// Stepped, 3 choices: from break_once on, the latent effect puts out a broken signal, and
// the instrument with several outputs does so on its last one.
inline constexpr std::uint32_t param_break = 8;
inline constexpr std::size_t param_slots = 9;

// Not a number, until the plugin is reset or activated again.
inline constexpr double break_once = 1.0;
// Infinity, however often it is reset.
inline constexpr double break_always = 2.0;

// The longest latency the latent effect takes, in frames.
inline constexpr std::int32_t max_test_latency = 8192;

// VST3: the note expressions that the instrument has for a key's pressure and the finger's way
// along it, as types of its own.
inline constexpr std::uint32_t pressure_expression = 100'001;
inline constexpr std::uint32_t slide_expression = 100'002;

// The note that makes the crash plugin crash.
inline constexpr std::int16_t crash_note_key = 127;

struct ParamSpec
{
    std::uint32_t id;
    std::string_view name;
    std::string_view unit;
    double min;
    double max;
    double default_value;
    std::int32_t steps;  // 0: continuous; n: n + 1 choices from min to max, whole numbers
    bool hidden;         // the plugin marks it hidden: a host does not list it
    bool read_only;      // the plugin marks it read-only: a host does not list it
};

inline constexpr std::array<ParamSpec, param_slots> all_params{{
    {param_gain, "Gain", "dB", -60.0, 12.0, 0.0, 0, false, false},
    {param_tone, "Tone", "", 0.0, 1.0, 0.5, 0, false, false},
    {param_mode, "Mode", "", 0.0, 3.0, 0.0, 3, false, false},
    {param_crash, "Crash", "", 0.0, 1.0, 0.0, 1, false, false},
    {param_crash_mode, "Crash mode", "", 0.0, 1.0, 0.0, 1, false, false},
    {param_hidden, "Hidden", "", 0.0, 1.0, 0.25, 0, true, false},
    {param_meter, "Meter", "", 0.0, 1.0, 0.75, 0, false, true},
    {param_latency, "Latency", "samples", 0.0, max_test_latency, 256.0, max_test_latency, false,
     false},
    {param_break, "Break", "", 0.0, break_always, 0.0, 2, false, false},
}};

inline constexpr std::array<std::uint32_t, 3> recorder_param_ids{param_gain, param_tone,
                                                                 param_mode};
// The effect also publishes a hidden and a read-only parameter, which a host's
// generic panel must leave out (PLG-20).
inline constexpr std::array<std::uint32_t, 5> effect_param_ids{param_gain, param_tone, param_mode,
                                                               param_hidden, param_meter};
inline constexpr std::array<std::uint32_t, 3> crash_param_ids{param_gain, param_crash,
                                                              param_crash_mode};
inline constexpr std::array<std::uint32_t, 3> latent_param_ids{param_gain, param_latency,
                                                               param_break};

inline constexpr std::array<std::uint32_t, 2> sidechain_param_ids{param_gain, param_latency};
inline constexpr std::array<std::uint32_t, 2> several_outputs_param_ids{param_gain, param_break};

// An output of a plugin after its first, and how much of what it plays there it puts
// out here.
struct OutputSpec
{
    std::string_view name;
    std::uint32_t channels;
    float share;
};
inline constexpr std::array<OutputSpec, 2> further_outputs{{
    {"Low", 2, 0.5f},
    {"High", 1, 0.25f},
}};

// What a plugin does to its own parameters when its Mode becomes `mode`, if a test
// asked for that (recorder_log.hpp).
struct ScriptedEdit
{
    enum class Kind
    {
        begin,
        value,
        end,
        // The parameter gets the value without the host being told which: only that
        // values changed.
        silent,
    };
    Kind kind;
    std::uint32_t param;
    double value;  // plain
};
inline constexpr std::array<ScriptedEdit, 4> drag_edits{{
    // A drag of the Gain control.
    {ScriptedEdit::Kind::begin, param_gain, 0.0},
    {ScriptedEdit::Kind::value, param_gain, -6.0},
    {ScriptedEdit::Kind::value, param_gain, -24.0},
    {ScriptedEdit::Kind::end, param_gain, 0.0},
}};
inline constexpr std::array<ScriptedEdit, 2> preset_edits{{
    // A preset picked from a menu.
    {ScriptedEdit::Kind::silent, param_gain, -12.0},
    {ScriptedEdit::Kind::silent, param_tone, 0.75},
}};
inline constexpr std::array<ScriptedEdit, 2> hold_edits{{
    // Gain taken hold of, moved and not let go.
    {ScriptedEdit::Kind::begin, param_gain, 0.0},
    {ScriptedEdit::Kind::value, param_gain, -36.0},
}};
constexpr std::span<const ScriptedEdit> scripted_edits(double mode)
{
    if (mode == 1.0) {
        return drag_edits;
    }
    if (mode == 2.0) {
        return preset_edits;
    }
    if (mode == 3.0) {
        return hold_edits;
    }
    return {};
}

struct PluginSpec
{
    std::string_view slug;  // names the bundle: evenflow-test-<slug>
    std::string_view clap_id;
    std::string_view name;
    std::string_view description;
    bool takes_audio_input;
    std::span<const std::uint32_t> param_ids;
    // VST3 class ids (processor and controller), as four 32-bit words each.
    std::array<std::uint32_t, 4> vst3_processor_id;
    std::array<std::uint32_t, 4> vst3_controller_id;
    std::span<const OutputSpec> further_outputs = {};
    bool takes_sidechain = false;
};

constexpr PluginSpec spec_for(Kind kind)
{
    switch (kind) {
    case Kind::recorder_instrument:
        return {"recorder-instrument",
                "org.evenflow.test.recorder-instrument",
                "Evenflow Test Recorder Instrument",
                "Plays a sine per note and records every note, parameter and modulation event",
                false,
                recorder_param_ids,
                {0x45564E46, 0x54455354, 0x52454349, 0x00000001},
                {0x45564E46, 0x54455354, 0x52454349, 0x00000002}};
    case Kind::recorder_effect:
        return {"recorder-effect",
                "org.evenflow.test.recorder-effect",
                "Evenflow Test Recorder Effect",
                "Applies a gain and records every note, parameter and modulation event",
                true,
                effect_param_ids,
                {0x45564E46, 0x54455354, 0x52454345, 0x00000001},
                {0x45564E46, 0x54455354, 0x52454345, 0x00000002}};
    case Kind::latent_effect:
        return {"latent-effect",
                "org.evenflow.test.latent-effect",
                "Evenflow Test Latent Effect",
                "Applies a gain and delays the sound by the latency it reports",
                true,
                latent_param_ids,
                {0x45564E46, 0x54455354, 0x4C41544E, 0x00000001},
                {0x45564E46, 0x54455354, 0x4C41544E, 0x00000002}};
    case Kind::several_outputs:
        return {"several-outputs",
                "org.evenflow.test.several-outputs",
                "Evenflow Test Several Outputs",
                "Plays a sine per note, on three outputs",
                false,
                several_outputs_param_ids,
                {0x45564E46, 0x54455354, 0x4F555453, 0x00000001},
                {0x45564E46, 0x54455354, 0x4F555453, 0x00000002},
                further_outputs};
    case Kind::sidechain:
        return {"sidechain",
                "org.evenflow.test.sidechain",
                "Evenflow Test Sidechain",
                "Applies a gain, takes its sidechain away and delays the sound",
                true,
                sidechain_param_ids,
                {0x45564E46, 0x54455354, 0x53494445, 0x00000001},
                {0x45564E46, 0x54455354, 0x53494445, 0x00000002},
                {},
                true};
    case Kind::crash:
    default:
        return {"crash",
                "org.evenflow.test.crash",
                "Evenflow Test Crash",
                "Crashes when its Crash parameter is raised or it gets note 127",
                false,
                crash_param_ids,
                {0x45564E46, 0x54455354, 0x43524153, 0x00000001},
                {0x45564E46, 0x54455354, 0x43524153, 0x00000002}};
    }
}

constexpr const ParamSpec& param_spec(std::uint32_t id)
{
    return all_params[id];
}

// Plain value from a VST3 normalised one, and back.
inline double plain_from_normalized(const ParamSpec& spec, double normalized)
{
    const double plain = spec.min + normalized * (spec.max - spec.min);
    return spec.steps > 0 ? std::round(plain) : plain;
}
inline double normalized_from_plain(const ParamSpec& spec, double plain)
{
    return (plain - spec.min) / (spec.max - spec.min);
}

}  // namespace evenflow::test_plugins
