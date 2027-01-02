// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/modulation_model.hpp>

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/plugin_parameters.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>
#include <random>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

namespace evenflow::app {

namespace {

const char* const track_gone = "That track is no longer in the Project.";
const char* const only_with_clips =
    "Only an Audio or MIDI Track has Clip Modulation, as its clips have the curves.";
const char* const enough_clip_modulation = "A track has at most 8 Clip Modulation modules.";
const char* const device_gone = "That device is no longer in the Project.";
const char* const lfo_gone = "That CV module is no longer in the Project.";
// Why a module cannot be changed as one of `Kind`.
template <engine::ModuleKind Kind>
std::string is_not()
{
    return "That CV module is another than " + std::string(Kind::words.name) + ".";
}
const char* const voice_gone = "That voice is no longer in the Project.";
const char* const macro_gone = "That Macro is no longer in the Project.";
const char* const amount_gone = "That mapping is no longer in the Project.";
const char* const second_range = "That parameter has a Range mapping already.";
const char* const no_strength = "That mapping is no Offset: it has no strength.";
const char* const not_loaded = "The plugin is not loaded, so its range is not known.";
const char* const could_not = "That could not be done.";

const char* gone_text(const engine::ModulationDestination& destination)
{
    struct Text {
        const char* operator()(const engine::MainVolumeDestination&) const { return could_not; }
        const char* operator()(const engine::CrossfaderDestination&) const { return could_not; }
        const char* operator()(const engine::GrooveAmountDestination&) const { return could_not; }
        const char* operator()(const engine::TrackVolumeDestination&) const { return track_gone; }
        const char* operator()(const engine::TrackPanDestination&) const { return track_gone; }
        const char* operator()(const engine::NotesJackDestination&) const { return track_gone; }
        const char* operator()(const engine::TrackMuteDestination&) const { return track_gone; }
        const char* operator()(const engine::SendLevelDestination&) const { return track_gone; }
        const char* operator()(const engine::LayerSettingDestination&) const
        {
            return "That Layer is no longer in the Project.";
        }
        const char* operator()(const engine::AmountDestination&) const { return amount_gone; }
        const char* operator()(const engine::MacroDestination&) const { return macro_gone; }
        const char* operator()(const engine::VoicePitchDestination&) const { return voice_gone; }
        const char* operator()(const engine::ModulatorSettingDestination&) const { return lfo_gone; }
        const char* operator()(const engine::CvLevelDestination&) const { return device_gone; }
        const char* operator()(const engine::EffectSettingDestination&) const { return device_gone; }
        const char* operator()(const engine::PluginParameterDestination&) const { return device_gone; }
        const char* operator()(const engine::LayerSelectorDestination&) const { return device_gone; }
    };
    return std::visit(Text{}, destination);
}

const engine::Track* track_of(const engine::Project& project, engine::TrackId id)
{
    const auto& tracks = project.tracks();
    const auto found = std::ranges::find(tracks, id, &engine::Track::id);
    return found == tracks.end() ? nullptr : &*found;
}

std::string full_name(const engine::Project& project, const engine::ModulationSource& source);

const engine::ModulationAmount* amount_of(const engine::Project& project, engine::AmountId id)
{
    const auto& amounts = project.amounts();
    const auto found = std::ranges::find(amounts, id, &engine::ModulationAmount::id);
    return found == amounts.end() ? nullptr : &*found;
}

// "10.0 ms late", "A block late"; empty in time.
std::string lateness_text(const std::optional<engine::ModulationLateness>& late,
                          std::uint32_t rate)
{
    if (!late || (!late->block && late->frames == 0)) {
        return {};
    }
    if (late->block) {
        return "A block late";
    }
    if (rate == 0) {
        return std::to_string(late->frames) + " samples late";
    }
    const double ms = static_cast<double>(late->frames) * 1000.0 / static_cast<double>(rate);
    char text[32];
    std::snprintf(text, sizeof text, "%.1f ms late", ms);
    return text;
}

// It has two values, so an Offset of the default strength would never move it
// from one to the other.
bool is_switch(const engine::DestinationRange& range)
{
    return range.steps == 2;
}

// A control that holds these two values and what is between them.
ControlSpec between(double a, double b)
{
    const double low = std::min(a, b);
    const double high = std::max(a, b);
    return {.min = low,
            .max = high > low ? high : low + 1.0,
            .default_value = low,
            .unit = {},
            .decimals = 2};
}

// "Voice 1 pitch".
std::string voice_name(std::size_t voice, engine::VoiceOutput output)
{
    const char* const name = output == engine::VoiceOutput::pitch  ? " pitch"
                             : output == engine::VoiceOutput::gate ? " gate"
                                                                   : " velocity";
    return "Voice " + std::to_string(voice + 1) + name;
}

// "Layer 2: " for a pitch and gate device in that Layer of an Instrument Stack, which can
// have several (STK-1); empty for the track's own.
std::string layer_of(const engine::Track& track, engine::DeviceId device)
{
    std::string name;
    engine::for_each_layer(track.devices, [&](const engine::StackDevice&,
                                              const engine::Layer& layer) {
        if (const engine::Device* const plays = engine::instrument_in(layer.devices);
            plays != nullptr && engine::id_of(*plays) == device) {
            name = layer.name + ": ";
        }
    });
    return name;
}

// "Bass: Voice 1 pitch"; "?" if the device is gone.
std::string voice_name(const engine::Project& project, engine::DeviceId device, std::size_t voice,
                       engine::VoiceOutput output)
{
    for (const engine::Track& track : project.tracks()) {
        if (track.device<engine::PitchGateDevice>(device) != nullptr) {
            return track.name + ": " + layer_of(track, device) + voice_name(voice, output);
        }
    }
    return "?";
}

// "Note velocity".
std::string note_name(engine::NoteValue value)
{
    switch (value) {
    case engine::NoteValue::velocity: return "Note velocity";
    case engine::NoteValue::pitch: return "Note pitch";
    case engine::NoteValue::gate: return "Note gate";
    case engine::NoteValue::bend: return "Note bend";
    case engine::NoteValue::pressure: return "Note pressure";
    case engine::NoteValue::slide: return "Note slide";
    case engine::NoteValue::release: return "Note release";
    case engine::NoteValue::random: break;
    }
    return "Note random";
}

// The MIDI Track whose voices the Source has a value for each of (VOX-1, VOX-2).
std::optional<engine::TrackId> track_of_voices(const engine::Project& project,
                                               const engine::ModulationSource& source)
{
    if (const auto* const note = std::get_if<engine::NoteValueSource>(&source)) {
        return note->track;
    }
    const auto* const output = std::get_if<engine::ModuleOutput>(&source);
    return output != nullptr && project.per_voice(output->module)
               ? project.modulator_owner(output->module).track
               : std::nullopt;
}

// Whether the Destination has a value for each voice of the track (VOX-3): a parameter of
// the Instrument it plays that takes modulation of each note, the pitch of a voice of its own
// pitch and gate device, or what moves something else per voice.
bool takes_voices(const engine::Project& project, engine::Engine& engine, engine::TrackId from,
                  const engine::ModulationDestination& destination)
{
    if (const auto* const to = std::get_if<engine::PluginParameterDestination>(&destination)) {
        const engine::Track* const track = project.track_with(to->device);
        if (track == nullptr) {
            return false;
        }
        const auto* const plugin = track->device<engine::PluginDevice>(to->device);
        const auto& sent = project.track(from).midi_output;
        const auto parameter = engine.plugins().parameter(to->device, to->parameter);
        return plugin != nullptr && plugin->role == engine::PluginRole::instrument
               && (track->id == from || (sent && sent->track == track->id)) && parameter
               && parameter->per_note;
    }
    if (const auto* const to = std::get_if<engine::VoicePitchDestination>(&destination)) {
        const engine::Track* const track = project.track_with(to->device);
        return track != nullptr && track->id == from;
    }
    if (const auto* const to = std::get_if<engine::ModulatorSettingDestination>(&destination)) {
        return track_of_voices(project, to->modulator) == from;
    }
    if (const auto* const to = std::get_if<engine::AmountDestination>(&destination)) {
        const auto moved = std::ranges::find(project.amounts(), to->amount,
                                             &engine::ModulationAmount::id);
        return moved != project.amounts().end()
               && (track_of_voices(project, moved->source) == from
                   || takes_voices(project, engine, from, moved->destination));
    }
    return false;
}

// "Per voice" or "Mono" (VOX-5), or empty for a Source with one value.
std::string voices_text(const engine::Project& project, engine::Engine& engine,
                        const engine::ModulationSource& source,
                        const engine::ModulationDestination& destination)
{
    const auto from = track_of_voices(project, source);
    if (!from) {
        return "";
    }
    return takes_voices(project, engine, *from, destination) ? "Per voice" : "Mono";
}

// The Stack that has the Macro, and its place there; null if it is gone.
std::pair<const engine::StackDevice*, std::size_t> stack_with(const engine::Track& track,
                                                              engine::MacroId macro)
{
    for (const engine::StackDevice* const stack : track.devices_of<engine::StackDevice>()) {
        const auto found = std::ranges::find(stack->macros, macro, &engine::Macro::id);
        if (found != stack->macros.end()) {
            return {stack, static_cast<std::size_t>(found - stack->macros.begin())};
        }
    }
    return {nullptr, 0};
}

// "Bass: Air", or "Bass: Effect Stack Macro 1" for a Macro without a name of its own;
// "?" if it is gone.
std::string macro_name(const engine::Project& project, engine::MacroId macro)
{
    const engine::Track* const track = project.track_with(macro);
    if (track == nullptr) {
        return "?";
    }
    const auto [stack, place] = stack_with(*track, macro);
    const std::string& own = stack->macros[place].name;
    return track->name + ": "
           + (own.empty() ? stack->name + " Macro " + std::to_string(place + 1) : own);
}

// "Drums: Gate opens", or "Drums: Gate 2 opens" for the second one of the track.
std::string open_gate_name(const engine::Project& project, engine::DeviceId gate)
{
    const engine::Track* const track = project.track_with(gate);
    if (track == nullptr) {
        return "?";
    }
    int number = 0;
    for (const engine::EffectDevice* const effect : track->devices_of<engine::EffectDevice>()) {
        number += effect->effect == engine::EffectKind::gate ? 1 : 0;
        if (effect->id == gate) {
            break;
        }
    }
    return track->name + ": Gate " + (number > 1 ? std::to_string(number) + " " : "") + "opens";
}

// The Source's name with its track's, as it is told apart from any other.
std::string full_name(const engine::Project& project, const engine::ModulationSource& source)
{
    if (const auto* voice = std::get_if<engine::VoiceSource>(&source)) {
        return voice_name(project, voice->device, voice->voice, voice->output);
    }
    if (const auto* macro = std::get_if<engine::MacroId>(&source)) {
        return macro_name(project, *macro);
    }
    if (const auto* note = std::get_if<engine::NoteValueSource>(&source)) {
        return project.has(source) ? project.track(note->track).name + ": " + note_name(note->value)
                                   : "?";
    }
    if (const auto* launches = std::get_if<engine::LaunchSource>(&source)) {
        return project.has(source) ? project.track(launches->track).name + ": Launches" : "?";
    }
    if (std::holds_alternative<engine::TransportSource>(source)) {
        return "Transport";
    }
    if (const auto* const gate = std::get_if<engine::OpenGateSource>(&source)) {
        return open_gate_name(project, gate->device);
    }
    const auto [id, output] = std::get<engine::ModuleOutput>(source);
    const engine::Modulator* const modulator = project.find_modulator(id);
    if (modulator == nullptr) {
        return {};
    }
    // Of one with several outputs, which (TOOL-4): "Bass: ATT 1 Out 2".
    const std::string which = engine::module_output_name(modulator->kind, output);
    const std::string name = modulator->name + (which.empty() ? "" : " " + which);
    const engine::ModulatorOwner owner = project.modulator_owner(id);
    if (!owner.track) {
        return name;
    }
    const engine::Track& track =
        *owner.track == engine::main_track ? project.main() : project.track(*owner.track);
    const std::string on = *owner.track == engine::main_track ? "Main" : track.name;
    const auto* const stack =
        owner.stack ? track.device<engine::StackDevice>(*owner.stack) : nullptr;
    return on + ": " + (stack != nullptr ? stack->name + ": " : "") + name;
}

// What the window shows of each kind of Destination, in one entry per kind: its
// name, the control that sets it, and how that control's values stand for its
// own (a volume's control has a lowest value that stands for silence, a pan's and
// a strength's are in percent). A kind without an entry does not compile.
template <typename Kind>
struct Shown;

// What an entry looks at.
struct Seen {
    const engine::Project& project;
    const engine::PluginHost& plugins;
};

std::string destination_name(const Seen& seen, const engine::ModulationDestination& destination);

// "Bass: Volume"; "?: Volume" if the track is gone.
std::string of_track(const engine::Project& project, engine::TrackId id, const char* parameter)
{
    const engine::Track* const track = track_of(project, id);
    return (track != nullptr ? track->name : std::string("?")) + ": " + parameter;
}

// Where a control's value is the value itself.
struct AsItIs {
    static double to_control(const engine::Project&, const auto&, double setting)
    {
        return setting;
    }
    static double from_control(const engine::Project&, const auto&, double value)
    {
        return value;
    }
};

// A volume, a Send's level: decibels, on the fader's control.
struct AsVolume {
    static double to_control(const engine::Project&, const auto&, double setting)
    {
        return MixerModel::control_from_volume(setting);
    }
    static double from_control(const engine::Project&, const auto&, double value)
    {
        return MixerModel::volume_from_control(value);
    }
};

template <>
struct Shown<engine::MainVolumeDestination> : AsVolume {
    static std::string name(const Seen&, const engine::MainVolumeDestination&)
    {
        return "Main: Volume";
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::MainVolumeDestination&)
    {
        return MixerModel::volume_control();
    }
};

template <>
struct Shown<engine::TrackVolumeDestination> : AsVolume {
    static std::string name(const Seen& seen, const engine::TrackVolumeDestination& volume)
    {
        return of_track(seen.project, volume.track, "Volume");
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::TrackVolumeDestination&)
    {
        return MixerModel::volume_control();
    }
};

template <>
struct Shown<engine::GrooveAmountDestination> {
    static std::string name(const Seen&, const engine::GrooveAmountDestination&)
    {
        return "Main: Groove amount";
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::GrooveAmountDestination&)
    {
        return MixerModel::groove_amount_control();
    }
    static double to_control(const engine::Project&, const engine::GrooveAmountDestination&,
                             double setting)
    {
        return setting;
    }
    static double from_control(const engine::Project&, const engine::GrooveAmountDestination&,
                               double value)
    {
        return value;
    }
};

template <>
struct Shown<engine::CrossfaderDestination> {
    static std::string name(const Seen&, const engine::CrossfaderDestination&)
    {
        return "Main: Crossfader";
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::CrossfaderDestination&)
    {
        return MixerModel::crossfader_control();
    }
    static double to_control(const engine::Project&, const engine::CrossfaderDestination&,
                             double setting)
    {
        return MixerModel::control_from_pan(setting);
    }
    static double from_control(const engine::Project&, const engine::CrossfaderDestination&,
                               double value)
    {
        return MixerModel::pan_from_control(value);
    }
};

template <>
struct Shown<engine::TrackPanDestination> {
    static std::string name(const Seen& seen, const engine::TrackPanDestination& pan)
    {
        return of_track(seen.project, pan.track, "Pan");
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::TrackPanDestination&)
    {
        return MixerModel::pan_control();
    }
    static double to_control(const engine::Project&, const engine::TrackPanDestination&,
                             double setting)
    {
        return MixerModel::control_from_pan(setting);
    }
    static double from_control(const engine::Project&, const engine::TrackPanDestination&,
                               double value)
    {
        return MixerModel::pan_from_control(value);
    }
};

template <>
struct Shown<engine::TrackMuteDestination> {
    static std::string name(const Seen& seen, const engine::TrackMuteDestination& mute)
    {
        return of_track(seen.project, mute.track, "Mute");
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::TrackMuteDestination&)
    {
        return MixerModel::mute_control();
    }
    static double to_control(const engine::Project&, const engine::TrackMuteDestination&,
                             double setting)
    {
        return setting;
    }
    // On or off, nothing between.
    static double from_control(const engine::Project&, const engine::TrackMuteDestination&,
                               double value)
    {
        return std::round(value);
    }
};

// "Bass: Layer 1"; "?" for what is gone.
std::string layer_name(const engine::Project& project, engine::LayerId id)
{
    const engine::Layer* const layer = project.layer(id);
    const engine::Track* const track = project.track_with(id);
    return (track != nullptr ? track->name : std::string("?")) + ": "
           + (layer != nullptr ? layer->name : std::string("?"));
}

// "Bass: Notes Pitch" (TOOL-51), in volts; of a Layer or a module, its name first.
template <>
struct Shown<engine::NotesJackDestination> : AsItIs {
    static std::string name(const Seen& seen, const engine::NotesJackDestination& to)
    {
        static constexpr std::array<const char*, 3> words{"Notes Pitch", "Notes Gate",
                                                          "Notes Velocity"};
        const std::string word = words.at(static_cast<std::size_t>(to.jack));
        if (const auto* const module = std::get_if<engine::ModulatorId>(&to.to)) {
            return full_name(seen.project, *module) + ": " + word;
        }
        if (const auto* const layer = std::get_if<engine::LayerId>(&to.to)) {
            return layer_name(seen.project, *layer) + " " + word;
        }
        return of_track(seen.project, std::get<engine::TrackId>(to.to), word.c_str());
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach& reach,
                               const engine::NotesJackDestination&)
    {
        return {.min = reach.range.min,
                .max = reach.range.max,
                .default_value = 0.0,
                .unit = "V",
                .decimals = 2};
    }
};

// A Layer's strip (STK-10): "Bass: Layer 1 Volume"; "?" for what is gone.
template <>
struct Shown<engine::LayerSettingDestination> {
    static std::string name(const Seen& seen, const engine::LayerSettingDestination& setting)
    {
        static constexpr std::array<const char*, 3> words{"Volume", "Pan", "Mute"};
        return layer_name(seen.project, setting.layer) + " "
               + words.at(static_cast<std::size_t>(setting.setting));
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::LayerSettingDestination& setting)
    {
        switch (setting.setting) {
        case engine::LayerSetting::volume: return MixerModel::volume_control();
        case engine::LayerSetting::pan: return MixerModel::pan_control();
        case engine::LayerSetting::mute: break;
        }
        return MixerModel::mute_control();
    }
    static double to_control(const engine::Project&,
                             const engine::LayerSettingDestination& setting, double value)
    {
        switch (setting.setting) {
        case engine::LayerSetting::volume: return MixerModel::control_from_volume(value);
        case engine::LayerSetting::pan: return MixerModel::control_from_pan(value);
        case engine::LayerSetting::mute: break;
        }
        return value;
    }
    static double from_control(const engine::Project&,
                               const engine::LayerSettingDestination& setting, double value)
    {
        switch (setting.setting) {
        case engine::LayerSetting::volume: return MixerModel::volume_from_control(value);
        case engine::LayerSetting::pan: return MixerModel::pan_from_control(value);
        case engine::LayerSetting::mute: break;
        }
        return std::round(value);
    }
};

// "Bass: Effect Stack Layer Selector" (STK-22); "?" for what is gone.
template <>
struct Shown<engine::LayerSelectorDestination> : AsItIs {
    static std::string name(const Seen& seen, const engine::LayerSelectorDestination& selector)
    {
        const engine::Track* const track = seen.project.track_with(selector.stack);
        const auto* const stack =
            track != nullptr ? track->device<engine::StackDevice>(selector.stack) : nullptr;
        return stack != nullptr ? track->name + ": " + stack->name + " Layer Selector" : "?";
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::LayerSelectorDestination&)
    {
        return ChainModel::selector_control();
    }
};

// A Macro (MAC-4), in percent.
template <>
struct Shown<engine::MacroDestination> {
    static std::string name(const Seen& seen, const engine::MacroDestination& set)
    {
        return macro_name(seen.project, set.macro);
    }
    static ControlSpec control(const Seen& seen, const engine::DestinationReach&,
                               const engine::MacroDestination& set)
    {
        const engine::Macro* const macro = seen.project.macro(set.macro);
        return ModulationModel::macro_control(macro != nullptr ? 100.0 * macro->default_value
                                                               : 0.0);
    }
    static double to_control(const engine::Project&, const engine::MacroDestination&,
                             double setting)
    {
        return 100.0 * setting;
    }
    static double from_control(const engine::Project&, const engine::MacroDestination&,
                               double value)
    {
        return value / 100.0;
    }
};

template <>
struct Shown<engine::SendLevelDestination> : AsVolume {
    static std::string name(const Seen& seen, const engine::SendLevelDestination& send)
    {
        const engine::Track* const to = track_of(seen.project, send.to);
        return of_track(seen.project, send.track, "Send to ")
               + (to != nullptr ? to->name : std::string("?"));
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::SendLevelDestination&)
    {
        return MixerModel::send_control();
    }
};

template <>
struct Shown<engine::CvLevelDestination> : AsItIs {
    static std::string name(const Seen& seen, const engine::CvLevelDestination& level)
    {
        for (const engine::Track& track : seen.project.tracks()) {
            for (const auto* const device : track.devices_of<engine::CvLevelDevice>()) {
                if (device->id == level.device) {
                    // The output tells a track's CV level devices apart.
                    return track.name + ": CV level"
                           + (device->output ? " (" + *device->output + ")" : std::string());
                }
            }
        }
        return "?";
    }
    // Volts, as far either way as its CV output reaches.
    static ControlSpec control(const Seen&, const engine::DestinationReach& reach,
                               const engine::CvLevelDestination&)
    {
        return ChainModel::cv_level_control(reach.range.max);
    }
};

template <>
struct Shown<engine::AmountDestination> {
    static std::string name(const Seen& seen, const engine::AmountDestination& strength)
    {
        const engine::ModulationAmount* const amount = amount_of(seen.project, strength.amount);
        if (amount == nullptr) {
            return "?";
        }
        // One that moves a third is named no further: they can go round.
        return "Strength on "
               + (std::holds_alternative<engine::AmountDestination>(amount->destination)
                      ? std::string("a strength")
                      : destination_name(seen, amount->destination))
               + " (" + full_name(seen.project, amount->source) + ")";
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::AmountDestination&)
    {
        return ModulationModel::strength_control();
    }
    static double to_control(const engine::Project&, const engine::AmountDestination&,
                             double setting)
    {
        return ModulationModel::control_from_strength(setting);
    }
    static double from_control(const engine::Project&, const engine::AmountDestination&,
                               double value)
    {
        return ModulationModel::strength_from_control(value);
    }
};

template <>
struct Shown<engine::PluginParameterDestination> : AsItIs {
    static std::string name(const Seen& seen, const engine::PluginParameterDestination& moved)
    {
        const auto parameter = seen.plugins.parameter(moved.device, moved.parameter);
        const engine::Track* const track = seen.project.track_with(moved.device);
        if (const auto* const plugin =
                track != nullptr ? track->device<engine::PluginDevice>(moved.device) : nullptr) {
            return track->name + ": "
                   + (parameter ? parameter->name
                                : "Parameter " + std::to_string(moved.parameter))
                   + " (" + plugin->name + ")";
        }
        return "?";
    }
    // Only one whose range is known has one, so the plugin has it.
    static ControlSpec control(const Seen& seen, const engine::DestinationReach& reach,
                               const engine::PluginParameterDestination& moved)
    {
        const auto parameter = seen.plugins.parameter(moved.device, moved.parameter);
        return parameter ? ParameterPanelModel::control_of(*parameter)
                         : between(reach.range.min, reach.range.max);
    }
};

template <>
struct Shown<engine::VoicePitchDestination> : AsItIs {
    static std::string name(const Seen& seen, const engine::VoicePitchDestination& pitch)
    {
        return voice_name(seen.project, pitch.device, pitch.voice, engine::VoiceOutput::pitch);
    }
    static ControlSpec control(const Seen&, const engine::DestinationReach&,
                               const engine::VoicePitchDestination&)
    {
        return ModulationModel::added_pitch_control();
    }
};

template <>
struct Shown<engine::EffectSettingDestination> {
    static std::string name(const Seen& seen, const engine::EffectSettingDestination& set)
    {
        const engine::EffectSetting* const setting = seen.project.effect_setting(set);
        const engine::Track* const track = seen.project.track_with(set.device);
        if (setting == nullptr || track == nullptr) {
            return "?";
        }
        const auto kind = track->device<engine::EffectDevice>(set.device)->effect;
        return track->name + ": " + std::string(setting->name) + " ("
               + std::string(engine::effect_type(kind).name) + ")";
    }
    // Only one that is still there has a range.
    static ControlSpec control(const Seen& seen, const engine::DestinationReach& reach,
                               const engine::EffectSettingDestination& set)
    {
        const engine::EffectSetting* const setting = seen.project.effect_setting(set);
        return setting != nullptr ? ChainModel::effect_setting_control(*setting)
                                  : between(reach.range.min, reach.range.max);
    }
    // Its settings say for themselves.
    static double to_control(const engine::Project& project,
                             const engine::EffectSettingDestination& set, double setting)
    {
        const engine::EffectSetting* const found = project.effect_setting(set);
        return found != nullptr ? ChainModel::control_from_effect_setting(*found, setting)
                                : setting;
    }
    static double from_control(const engine::Project& project,
                               const engine::EffectSettingDestination& set, double value)
    {
        const engine::EffectSetting* const found = project.effect_setting(set);
        return found != nullptr ? ChainModel::effect_setting_from_control(*found, value) : value;
    }
};

// A Modulator's setting: in its kind's table, as an effect's are.
template <>
struct Shown<engine::ModulatorSettingDestination> {
    static const engine::EffectSetting* setting_of(const engine::Project& project,
                                                   const engine::ModulatorSettingDestination& set)
    {
        const engine::Modulator* const modulator = project.find_modulator(set.modulator);
        if (modulator == nullptr) {
            return nullptr;
        }
        const auto settings = engine::modulator_settings(modulator->kind);
        return set.setting < settings.size() ? &settings[set.setting] : nullptr;
    }
    static std::string name(const Seen& seen, const engine::ModulatorSettingDestination& set)
    {
        const engine::EffectSetting* const setting = setting_of(seen.project, set);
        return setting != nullptr
                   ? full_name(seen.project, set.modulator) + " " + std::string(setting->name)
                   : std::string("?");
    }
    static ControlSpec control(const Seen& seen, const engine::DestinationReach& reach,
                               const engine::ModulatorSettingDestination& set)
    {
        const engine::EffectSetting* const setting = setting_of(seen.project, set);
        return setting != nullptr ? ChainModel::effect_setting_control(*setting)
                                  : between(reach.range.min, reach.range.max);
    }
    static double to_control(const engine::Project& project,
                             const engine::ModulatorSettingDestination& set, double value)
    {
        const engine::EffectSetting* const setting = setting_of(project, set);
        return setting != nullptr ? ChainModel::control_from_effect_setting(*setting, value)
                                  : value;
    }
    static double from_control(const engine::Project& project,
                               const engine::ModulatorSettingDestination& set, double value)
    {
        const engine::EffectSetting* const setting = setting_of(project, set);
        return setting != nullptr ? ChainModel::effect_setting_from_control(*setting, value)
                                  : value;
    }
};

template <typename Kind>
using ShownOf = Shown<std::remove_cvref_t<Kind>>;

std::string destination_name(const Seen& seen, const engine::ModulationDestination& destination)
{
    return std::visit(
        [&seen](const auto& kind) { return ShownOf<decltype(kind)>::name(seen, kind); },
        destination);
}

ControlSpec control_of(const Seen& seen, const engine::DestinationReach& reach,
                       const engine::ModulationDestination& destination)
{
    return std::visit(
        [&](const auto& kind) { return ShownOf<decltype(kind)>::control(seen, reach, kind); },
        destination);
}

double control_of(const engine::Project& project,
                            const engine::ModulationDestination& destination, double setting)
{
    return std::visit(
        [&](const auto& kind) {
            return ShownOf<decltype(kind)>::to_control(project, kind, setting);
        },
        destination);
}

double setting_from_control(const engine::Project& project,
                            const engine::ModulationDestination& destination, double value)
{
    return std::visit(
        [&](const auto& kind) {
            return ShownOf<decltype(kind)>::from_control(project, kind, value);
        },
        destination);
}

} // namespace

ModulationModel::ModulationModel(ProjectSession& session, engine::Engine& engine,
                                 CvSpanSource cv_span)
    : session_(session), engine_(engine), cv_span_(std::move(cv_span))
{
}

const engine::ModulationAmount* ModulationModel::find(engine::AmountId id) const
{
    return amount_of(session_.project(), id);
}

std::string ModulationModel::destination_name(
    const engine::ModulationDestination& destination) const
{
    return app::destination_name(Seen{session_.project(), engine_.plugins()}, destination);
}

std::optional<ModulationModel::ControlView>
ModulationModel::control(const engine::ModulationDestination& destination) const
{
    const engine::Project& project = session_.project();
    const auto reach = project.has(destination) ? reach_of(destination) : std::nullopt;
    if (!reach) {
        return std::nullopt;
    }
    const auto on_control = [&](double value) {
        return control_of(project, destination, value);
    };
    ControlView view{.name = destination_name(destination),
                     .control = reach->control,
                     .value = on_control(reach->setting),
                     .modulation = control_modulation(project, engine_, destination)
                                       .in_units(on_control),
                     .range = reach->range,
                     .own = reach->setting};
    view.value = view.modulation.shown(view.value);
    // "Bass: Feedback (Delay)": its place says the rest.
    if (const auto on = project.track_of(destination);
        on && !std::holds_alternative<engine::AmountDestination>(destination)) {
        const engine::Track* const track =
            *on == engine::main_track ? &project.main() : track_of(project, *on);
        const std::string before = (*on == engine::main_track ? "Main" : track->name) + ": ";
        if (view.name.starts_with(before)) {
            view.name.erase(0, before.size());
        }
    }
    if (const auto* const effect = std::get_if<engine::EffectSettingDestination>(&destination)) {
        view.setting = project.effect_setting(*effect);
        view.name = view.setting->name;
    } else if (const auto* const parameter =
                   std::get_if<engine::PluginParameterDestination>(&destination)) {
        if (const auto known =
                engine_.plugins().parameter(parameter->device, parameter->parameter)) {
            view.name = known->name;
        }
    } else if (const auto* const of =
                   std::get_if<engine::ModulatorSettingDestination>(&destination)) {
        view.setting = Shown<engine::ModulatorSettingDestination>::setting_of(project, *of);
    } else if (const auto* const macro = std::get_if<engine::MacroDestination>(&destination)) {
        const engine::Track& track = *project.track_with(macro->macro);
        const auto [stack, place] = stack_with(track, macro->macro);
        view.name = macro_view(track, *stack, place).name; // as its Stack has it
    }
    return view;
}

double ModulationModel::own_value(const engine::ModulationDestination& destination,
                                  double value) const
{
    return setting_from_control(session_.project(), destination, value);
}

double ModulationModel::control_value(const engine::ModulationDestination& destination,
                                      double own) const
{
    return control_of(session_.project(), destination, own);
}

std::optional<ModulationModel::Reach> ModulationModel::reach_of(
    const engine::ModulationDestination& destination) const
{
    const engine::Project& project = session_.project();
    const auto reach = engine::destination_reach(
        project, surroundings(), destination);
    if (!reach) {
        return std::nullopt;
    }
    return Reach{reach->range, control_of(Seen{project, engine_.plugins()}, *reach, destination),
                 reach->base_value};
}

const std::vector<engine::Modulator>* ModulationModel::find(const Target& target) const
{
    if (target.project != session_.generation()) {
        return nullptr;
    }
    if (target.stack) {
        const engine::Track* const track = session_.project().track_with(*target.stack);
        const auto* const stack =
            track != nullptr ? track->device<engine::StackDevice>(*target.stack) : nullptr;
        return stack != nullptr ? &stack->modulators : nullptr;
    }
    if (!target.track) {
        return &session_.project().modulators();
    }
    if (*target.track == engine::main_track) {
        return &session_.project().main().modulators;
    }
    const engine::Track* const track = track_of(session_.project(), *target.track);
    return track != nullptr ? &track->modulators : nullptr;
}

std::string ModulationModel::missing(const Target& target, engine::ModulatorId id) const
{
    const std::vector<engine::Modulator>* const modulators = find(target);
    if (modulators == nullptr) {
        return track_gone;
    }
    return std::ranges::count(*modulators, id, &engine::Modulator::id) == 0 ? lfo_gone
                                                                           : std::string();
}

bool ModulationModel::has(const Picked& picked) const
{
    return picked.project == session_.generation() && session_.project().has(picked.source);
}

std::string ModulationModel::mapped_voices(const engine::ModulationDestination& destination) const
{
    return source_waits() ? voices_text(session_.project(), engine_, mapping_->source, destination)
                     : std::string();
}

std::vector<ModulationModel::SourceGroup> ModulationModel::source_groups(const View& view) const
{
    const engine::Project& project = session_.project();
    const auto item = [&project](const engine::ModulationSource& source, const std::string& name) {
        return SourceItem{.source = source,
                          .kind = source_kind(project, source),
                          .tag = project.tag_of(source),
                          .name = name,
                          .colour = {},
                          .mappings = static_cast<std::size_t>(std::ranges::count(
                              project.amounts(), source, &engine::ModulationAmount::source)),
                          .output = {},
                          .target = {}};
    };
    using Kind = SourceGroup::Kind;
    SourceGroup track{.kind = Kind::track, .of = view.track_name, .target = view.track, .items = {}};
    SourceGroup notes{.kind = Kind::notes, .of = view.track_name, .target = {}, .items = {}};
    SourceGroup whole{.kind = Kind::project, .of = {}, .target = view.project, .items = {}};
    for (const ModuleView& module : view.modules) {
        SourceItem shown = item(module.id, module.name);
        shown.on = module.modulator.on;
        shown.colour = module.modulator.colour;
        shown.output = module.output;
        shown.target = module.target;
        (module.target == view.project ? whole : track).items.push_back(std::move(shown));
    }
    for (const MacroView& macro : view.macros) {
        track.items.push_back(item(macro.id, macro.name));
        track.items.back().colour = macro.colour;
    }
    for (const NoteView& note : view.notes) {
        notes.items.push_back(item(note.source, note.name));
    }
    for (const VoiceView& voice : view.voices) {
        notes.items.push_back(item(voice.source, voice.name));
    }
    std::vector<SourceGroup> groups;
    if (view.track) {
        groups.push_back(std::move(track));
    }
    if (!notes.items.empty()) {
        groups.push_back(std::move(notes));
    }
    groups.push_back(std::move(whole));
    return groups;
}

bool ModulationModel::has_own_view(const engine::ModulatorKind& kind) noexcept
{
    return std::holds_alternative<engine::Lfo>(kind)
           || std::holds_alternative<engine::Envelope>(kind)
           || std::holds_alternative<engine::StepSequencer>(kind)
           || std::holds_alternative<engine::Follower>(kind)
           || std::holds_alternative<engine::RandomModulator>(kind)
           || std::holds_alternative<engine::ClipModulation>(kind);
}

bool ModulationModel::has_own_view(const engine::ModulationSource& source) const
{
    const auto* const output = std::get_if<engine::ModuleOutput>(&source);
    const engine::Modulator* const module =
        output != nullptr ? session_.project().find_modulator(output->module) : nullptr;
    return module == nullptr || has_own_view(module->kind);
}

const ModulationModel::ModuleView* ModulationModel::View::module(engine::ModulatorId id) const
{
    const auto found = std::ranges::find(modules, id, &ModuleView::id);
    return found != modules.end() ? &*found : nullptr;
}

const ModulationModel::ModuleView* ModulationModel::View::selected_module() const
{
    const auto* const output = selected ? std::get_if<engine::ModuleOutput>(&*selected) : nullptr;
    return output != nullptr ? module(output->module) : nullptr;
}

std::string ModulationModel::tag_of(const engine::ModulationSource& source) const
{
    return session_.project().tag_of(source);
}

look::Source ModulationModel::kind_of(const engine::ModulationSource& source) const
{
    return source_kind(session_.project(), source);
}

std::optional<engine::TrackId>
ModulationModel::track_owning(const engine::ModulationSource& source) const
{
    const engine::Project& project = session_.project();
    if (const auto* const output = std::get_if<engine::ModuleOutput>(&source)) {
        return project.modulator_owner(output->module).track;
    }
    if (const auto* const note = std::get_if<engine::NoteValueSource>(&source)) {
        return note->track;
    }
    if (const auto* const launches = std::get_if<engine::LaunchSource>(&source)) {
        return launches->track;
    }
    if (std::holds_alternative<engine::TransportSource>(source)) {
        return std::nullopt;
    }
    const auto* const voice = std::get_if<engine::VoiceSource>(&source);
    const auto* const gate = std::get_if<engine::OpenGateSource>(&source);
    const engine::Track* const track =
        voice != nullptr  ? project.track_with(voice->device)
        : gate != nullptr ? project.track_with(gate->device)
                          : project.track_with(std::get<engine::MacroId>(source));
    return track != nullptr ? std::optional(track->id) : std::nullopt;
}

std::string ModulationModel::name_of(const engine::ModulationSource& source) const
{
    return full_name(session_.project(), source);
}

ModulationModel::View ModulationModel::view() const
{
    View view;
    const engine::Project& project = session_.project();
    const auto list = [&](const engine::ModulationSource& source, const std::string& name) {
        if (selected_ && selected_->project == session_.generation()
            && selected_->source == source) {
            view.selected = source;
            view.selected_name = name;
        }
    };
    const auto add = [&](const Target& target, const std::vector<engine::Modulator>& modulators,
                         const std::string& prefix = {}) {
        for (const engine::Modulator& modulator : modulators) {
            view.modules.push_back({.id = modulator.id,
                                    .target = target,
                                    .name = prefix + modulator.name,
                                    .modulator = modulator,
                                    .output = engine_.modulator_output(modulator.id)});
            list(modulator.id, view.modules.back().name);
        }
    };
    view.project = {session_.generation(), std::nullopt};
    add(view.project, project.modulators());
    view.owners.push_back({view.project, "Project"});
    view.owners.push_back({{session_.generation(), engine::main_track}, "Main"});
    for (const engine::Track& track : project.tracks()) {
        view.owners.push_back({{session_.generation(), track.id}, track.name});
    }

    const GridModel::Selection selection = session_.grid().selection();
    using Kind = GridModel::Selection::Kind;
    if ((selection.kind == Kind::track || selection.kind == Kind::clip
         || selection.kind == Kind::empty_slot)
        && selection.track < project.tracks().size()) {
        const engine::Track& track = project.tracks()[selection.track];
        view.track = Target{session_.generation(), track.id};
        view.track_name = track.name;
        add(*view.track, track.modulators);
        for (const engine::PitchGateDevice* const device :
             track.devices_of<engine::PitchGateDevice>()) {
            using enum engine::VoiceOutput;
            for (std::size_t voice = 0; voice < device->voices.size(); ++voice) {
                for (const engine::VoiceOutput output : {pitch, gate, velocity}) {
                    view.voices.push_back(
                        {.source = {.device = device->id, .voice = voice, .output = output},
                         .name = layer_of(track, device->id) + voice_name(voice, output)});
                    list(view.voices.back().source, view.voices.back().name);
                }
            }
        }
    }
    if (view.track && project.track(*view.track->track).kind == engine::TrackKind::midi) {
        using enum engine::NoteValue;
        for (const engine::NoteValue value :
             {velocity, pitch, random, bend, pressure, slide, release}) {
            view.notes.push_back(
                {.source = {.track = *view.track->track, .value = value}, .name = note_name(value)});
            list(view.notes.back().source, view.notes.back().name);
        }
    }
    if (selection.kind == Kind::main) {
        view.track = Target{session_.generation(), engine::main_track};
        view.track_name = "Main";
        add(*view.track, project.main().modulators);
    }
    if (view.track) {
        const engine::Track& track = *view.track->track == engine::main_track
                                         ? project.main()
                                         : project.track(*view.track->track);
        const std::vector<const engine::StackDevice*> stacks =
            track.devices_of<engine::StackDevice>();
        for (const engine::StackDevice* const stack : stacks) {
            const Target target{session_.generation(), *view.track->track, stack->id};
            view.owners.push_back({target, track.name + ": " + stack->name});
            add(target, stack->modulators, stack->name + ": ");
        }
        for (const engine::StackDevice* const stack : stacks) {
            for (std::size_t n = 0; n < stack->macros.size(); ++n) {
                view.macros.push_back(macro_view(track, *stack, n));
                if (stacks.size() > 1) {
                    view.macros.back().name = stack->name + ": " + view.macros.back().name;
                }
                list(view.macros.back().id, view.macros.back().name);
            }
        }
    }
    // By kind; those that only have a strip all together.
    std::ranges::stable_sort(view.modules, {}, [](const ModuleView& module) {
        const engine::ModulatorKind& kind = module.modulator.kind;
        return has_own_view(kind) ? kind.index() : std::variant_size_v<engine::ModulatorKind>;
    });
    if (source_waits()) {
        view.mapping = mapping_->source;
        view.mapping_source = full_name(project, mapping_->source);
        view.mapping_per_voice = track_of_voices(project, mapping_->source).has_value();
    }
    if (const auto touched = session_.touched()) {
        const auto parameter = engine_.plugins().parameter(touched->device, touched->parameter);
        view.touched = TouchedView{
            .destination = *touched,
            .name = destination_name(*touched),
            .mappable = parameter && engine::is_destination(*parameter),
            .voices = mapped_voices(*touched)};
    }
    if (!view.selected) {
        return view;
    }
    if (const auto* const modulator = std::get_if<engine::ModuleOutput>(&*view.selected)) {
        view.can_be_per_voice = project.can_be_per_voice(modulator->module);
        view.per_voice = project.per_voice(modulator->module);
    }
    for (const engine::ModulationAmount& amount : project.amounts()) {
        if (amount.source != *view.selected) {
            continue;
        }
        AmountView shown{.id = amount.id,
                         .destination = destination_name(amount.destination),
                         .curve = amount.curve,
                         .unipolar = amount.unipolar,
                         .source_unipolar = project.goes_one_way(amount.source),
                         .mode = amount.mode};
        const auto reach = reach_of(amount.destination);
        shown.pitched = reach && reach->range.pitched;
        shown.lateness = lateness_text(engine_.amount_lateness(amount.id), engine_.device_rate());
        shown.voices = voices_text(project, engine_, amount.source, amount.destination);
        if (amount.mode == engine::ModulationMode::offset) {
            shown.strength = amount.strength;
            shown.modulation =
                control_modulation(project, engine_, engine::AmountDestination{amount.id});
        } else if (amount.mode == engine::ModulationMode::range) {
            shown.minimum = control_of(project, amount.destination, amount.minimum);
            shown.maximum = control_of(project, amount.destination, amount.maximum);
            // Of a plugin that is not loaded only the two ends are known.
            shown.minimum_control = shown.maximum_control =
                reach ? reach->control : between(shown.minimum, shown.maximum);
            shown.minimum_control.default_value = shown.minimum_control.min;
            shown.maximum_control.default_value = shown.maximum_control.max;
        }
        view.amounts.push_back(std::move(shown));
    }
    return view;
}

template <class Make>
std::string ModulationModel::edit(EditName name, Make&& make, Gesture gesture, Delivery delivery)
{
    try {
        return session_.editor().edit(std::move(name), std::forward<Make>(make), gesture, delivery);
    } catch (const std::exception&) {
        // What the Project refuses is refused here first; this is for what was
        // missed, so that it is a message and not the end of the app.
        return could_not;
    }
}

// ---- CV modules ---------------------------------------------------------------

engine::ModulatorId ModulationModel::put_module(engine::ModulatorKind kind,
                                                engine::ModulatorOwner owner)
{
    if (engine::Lfo* const lfo = std::get_if<engine::Lfo>(&kind)) {
        lfo->synced = true;
    }
    engine::Project& project = session_.project();
    const engine::ModulatorId added = project.add_module(std::move(kind), owner);
    if (std::holds_alternative<engine::Segments>(project.modulator(added).kind)) {
        // It moves a control over all of its way.
        engine::Modulator module = project.modulator(added);
        module.outputs.resize(engine::Segments::curve + 1);
        module.outputs[engine::Segments::curve].range = engine::OutputRange::up_10;
        project.set_modulator(module);
    }
    if (const auto preset = default_preset_
                                ? default_preset_(engine::preset_kind(project.modulator(added)))
                                : std::nullopt) {
        project.replace_settings(added, preset->content,
                                 std::get<engine::ModulatorId>(preset->what));
    }
    return added;
}

std::string ModulationModel::add_module(const Target& target, const engine::ModulatorKind& kind)
{
    if (find(target) == nullptr) {
        return track_gone;
    }
    if (std::holds_alternative<engine::ClipModulation>(kind)) {
        if (!takes_clip_modulation(target)) {
            return only_with_clips;
        }
        if (!can_add_clip_modulation(target)) {
            return enough_clip_modulation;
        }
    }
    return edit(std::string("Add ") + engine::modulator_kind_name(kind), [&]() -> std::string {
        select(put_module(kind, target.owner()));
        return {};
    });
}

std::string ModulationModel::remove_modulator(const Target& target, engine::ModulatorId id)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    return edit("Remove " + kind_name(id), [&]() -> std::string {
        session_.project().remove_modulator(id);
        if (mapping_ && mapping_->source == engine::ModulationSource{id}) {
            mapping_.reset();
        }
        return {};
    });
}

template <class Change>
std::string ModulationModel::change_modulator(const Target& target, engine::ModulatorId id,
                                              EditName name, Gesture gesture, Change&& change,
                                              std::optional<std::size_t> setting)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    const engine::Modulator& now = session_.project().modulator(id);
    engine::Modulator changed = now;
    if (std::string reason = std::forward<Change>(change)(changed); !reason.empty()) {
        return reason;
    }
    if (setting
        && take_over(session_.project(), engine_,
                     engine::ModulatorSettingDestination{id, *setting},
                     engine::modulator_setting(changed, *setting))) {
        return {};
    }
    if (changed == now) {
        return {};
    }
    return edit(
        std::move(name),
        [&]() -> std::string {
            session_.project().set_modulator(changed);
            return {};
        },
        gesture, Delivery::every(drag_interval));
}

namespace {
// A rate that is set is the one it goes by, and so is a length in notes.
void go_by(engine::Modulator& modulator, std::size_t setting)
{
    if (engine::Lfo* const lfo = modulator.lfo()) {
        lfo->synced = setting == engine::LfoSetting::cycle
                      || (lfo->synced && setting != engine::LfoSetting::rate);
    } else if (engine::StepSequencer* const sequencer = modulator.step_sequencer()) {
        sequencer->synced = setting == engine::StepSequencerSetting::length
                            || (sequencer->synced && setting != engine::StepSequencerSetting::rate);
    } else if (engine::RandomModulator* const random = modulator.random()) {
        random->synced = setting == engine::RandomSetting::length
                         || (random->synced && setting != engine::RandomSetting::rate);
    } else if (engine::Follower* const follower = modulator.follower()) {
        follower->delay_synced = setting == engine::FollowerSetting::delay_note
                                 || (follower->delay_synced
                                     && setting != engine::FollowerSetting::delay);
    }
}
} // namespace

std::string ModulationModel::change_module(
    engine::ModulatorId id, const std::string& name,
    const std::function<std::string(engine::ModulatorKind&)>& change, Gesture gesture)
{
    if (session_.project().find_modulator(id) == nullptr) {
        return lfo_gone;
    }
    return change_modulator(target_of(id), id, played(name), gesture,
                            [&](engine::Modulator& module) { return change(module.kind); });
}

double ModulationModel::first_strength(const engine::ModulationDestination& destination) const
{
    const auto reach = reach_of(destination);
    return reach && (is_switch(reach->range) || reach->range.volts)
               ? engine::ModulationAmount::max_strength
               : engine::ModulationAmount::default_strength;
}

std::string ModulationModel::set_output_range(engine::ModulatorId id, std::size_t output,
                                              engine::OutputRange range)
{
    if (session_.project().find_modulator(id) == nullptr) {
        return lfo_gone;
    }
    return change_modulator(target_of(id), id, "Change Output Range", {},
                            [&](engine::Modulator& module) {
                                if (module.outputs.size() <= output) {
                                    module.outputs.resize(output + 1);
                                }
                                module.outputs[output].range = range;
                                return std::string();
                            });
}

double ModulationModel::seconds_of(const engine::LfoCycle& length) const
{
    const engine::Project& project = session_.project();
    const engine::Tick bar = project.time_signature().ticks_per_bar();
    return static_cast<double>(length.ticks(bar))
           / static_cast<double>(engine::ticks_per_quarter_note) * 60.0 / project.tempo().bpm();
}

std::string ModulationModel::set_setting(engine::ModulatorId id, std::size_t setting, double value,
                                         Gesture gesture)
{
    const engine::Project& project = session_.project();
    const engine::Modulator* const now = project.find_modulator(id);
    if (now == nullptr) {
        return lfo_gone;
    }
    const auto settings = engine::modulator_settings(now->kind);
    if (setting >= settings.size() || std::isnan(value)) {
        return could_not;
    }
    const std::string what = kind_name(id);
    const std::string_view key = settings[setting].key;
    return change_modulator(
        target_of(id), id,
        played(key == "synced" ? (value >= 0.5 ? "Sync " : "Unsync ") + what
               : key == "hold" && settings[setting].type == engine::EffectSetting::Type::flag
                   ? (value >= 0.5 ? "Hold " : "Release ") + what
               : settings[setting].type == engine::EffectSetting::Type::list
                       && (key == "cycle" || key == "length") // how long a cycle or a step takes
                   ? "Change " + what + " Rate"
                   : "Change " + what + " " + std::string(settings[setting].name)),
        gesture,
        [&](engine::Modulator& modulator) -> std::string {
            value = std::clamp(value, settings[setting].min, settings[setting].max);
            const bool levels = engine::has_level_and_bias(modulator.kind);
            if (levels && setting == engine::ModulatorSetting::level) {
                modulator.level = value;
            } else if (levels && setting == engine::ModulatorSetting::bias) {
                modulator.bias = value;
            } else {
                std::visit(
                    [&]<class Kind>(Kind& kind) {
                        engine::set_modulator_setting(kind, setting, value);
                    },
                    modulator.kind);
            }
            go_by(modulator, setting);
            return {};
        },
        setting);
}

ControlModulation
ModulationModel::modulation_of(const engine::ModulationDestination& destination) const
{
    return control_modulation(session_.project(), engine_, destination);
}

std::optional<std::size_t> ModulationModel::gate_step(engine::ModulatorId module,
                                                      std::size_t row) const
{
    return engine_.gate_step(module, row);
}

std::optional<double> ModulationModel::volts(const engine::ModuleOutput& output) const
{
    return engine_.output_volts(output);
}

ModulationModel::SettingView ModulationModel::setting(const engine::Modulator& module,
                                                      std::size_t setting) const
{
    const engine::EffectSetting& of = engine::modulator_settings(module.kind)[setting];
    SettingView view{.index = setting,
                     .shown = {.name = std::string(of.name),
                               .type = of.type,
                               .control = ChainModel::effect_setting_control(of),
                               .choices = {},
                               .value = engine::modulator_setting(module, setting),
                               .modulatable = of.modulated,
                               .modulation = modulation_of(engine::ModulatorSettingDestination{
                                   .modulator = module.id, .setting = setting})},
                     .in_use = in_use(module, setting)};
    for (const engine::EffectSettingChoice& choice : of.choices) {
        view.shown.choices.emplace_back(choice.name);
    }
    view.shown.value = view.shown.modulation.shown(view.shown.value);
    return view;
}

bool ModulationModel::in_use(const engine::Modulator& module, std::size_t setting)
{
    if (const auto* const curve = std::get_if<engine::Segments>(&module.kind)) {
        using S = engine::Segments;
        using Part = S::Segment;
        if (setting < S::segment) { // the others are drawn, or buttons in the head
            return setting == S::order && curve->by_steps;
        }
        const Part& segment = curve->segments.at((setting - S::segment) / Part::count);
        const bool waits = segment.kind == engine::SegmentKind::wait;
        switch ((setting - S::segment) % Part::count) {
        case Part::time: return !waits && !segment.synced;
        case Part::sync: return !waits;
        case Part::note: return !waits && segment.synced;
        case Part::bends: return segment.kind == engine::SegmentKind::ramp;
        case Part::glides: return segment.kind != engine::SegmentKind::ramp;
        case Part::off: return waits;
        default: return true;
        }
    }
    if (const auto* const frames = std::get_if<engine::Keyframes>(&module.kind)) {
        using S = engine::Keyframes;
        return setting < S::channel || (setting - S::channel) % S::Channel::count != S::Channel::curve
               || frames->channels.at((setting - S::channel) / S::Channel::count).move
                      == engine::KeyframeMove::bend;
    }
    if (const engine::Lfo* const lfo = module.lfo()) {
        using S = engine::LfoSetting;
        return setting == S::rate ? !lfo->synced : setting != S::cycle || lfo->synced;
    }
    if (const engine::Envelope* const envelope = module.envelope()) {
        using S = engine::EnvelopeSetting;
        using Mode = engine::EnvelopeMode;
        const Mode mode = envelope->mode;
        switch (setting) {
        case S::delay:
        case S::hold: return mode == Mode::dahdsr;
        case S::decay:
        case S::decay_curve: return mode != Mode::ar && mode != Mode::asr;
        case S::sustain: return mode == Mode::adsr || mode == Mode::dahdsr;
        case S::release:
        case S::release_curve: return mode != Mode::ad;
        default: return true;
        }
    }
    if (const engine::StepSequencer* const sequencer = module.step_sequencer()) {
        using S = engine::StepSequencerSetting;
        return setting == S::rate ? !sequencer->synced : setting != S::length || sequencer->synced;
    }
    if (const engine::Follower* const follower = module.follower()) {
        using S = engine::FollowerSetting;
        const bool decibels = follower->scale == engine::FollowerScale::decibels;
        switch (setting) {
        case S::low_cut_hz: return follower->low_cut;
        case S::high_cut_hz: return follower->high_cut;
        case S::floor:
        case S::ceiling: return decibels;
        case S::delay: return !follower->delay_synced;
        case S::delay_note: return follower->delay_synced;
        default: return true;
        }
    }
    if (const engine::RandomModulator* const random = module.random()) {
        using S = engine::RandomSetting;
        return setting == S::rate     ? !random->synced
               : setting == S::length ? random->synced
                                      : uses(random->algorithm, setting);
    }
    if (const auto* const slew = std::get_if<engine::Slew>(&module.kind)) {
        using S = engine::Slew;
        const bool by_note = setting == S::rise_note || setting == S::fall_note;
        const bool by_time = setting == S::rise || setting == S::fall;
        return slew->synced ? !by_time : !by_note;
    }
    if (const auto* const div_mult = std::get_if<engine::DivMult>(&module.kind)) {
        const bool divides = div_mult->mode == engine::DivMultMode::divide;
        return setting == engine::DivMult::later      ? divides
               : setting == engine::DivMult::long_for ? !divides
                                                      : true;
    }
    if (const auto* const quantizer = std::get_if<engine::Quantizer>(&module.kind)) {
        using S = engine::Quantizer;
        return setting == S::tuned || setting == S::signal || setting == S::gates
               || (!quantizer->by_tuning && (setting != S::steps || quantizer->equal_steps));
    }
    return true;
}

std::vector<ModulationModel::Choice> ModulationModel::choices(const engine::Modulator& module)
{
    const engine::ModulatorId id = module.id;
    const Target target = target_of(id);
    if (const auto* const notes = std::get_if<engine::NotesToCv>(&module.kind)) {
        return {{.name = "Puts Out",
                 .choices = {"Most recent", "Lowest", "Highest"},
                 .value = static_cast<std::size_t>(notes->which),
                 .choose = [this, id, target](std::size_t chosen) {
                     return change_kind<engine::NotesToCv>(
                         target, id, "Change Notes to CV", {}, [&](engine::NotesToCv& changed) {
                             changed.which = static_cast<engine::NoteChoice>(chosen);
                             return std::string();
                         });
                 }}};
    }
    if (const auto* const in = std::get_if<engine::HardwareCvIn>(&module.kind)) {
        std::vector<std::string> names;
        for (const engine::CvInput& input : engine_.connections().cv_inputs) {
            names.push_back(input.name);
        }
        const auto place = static_cast<std::size_t>(std::ranges::find(names, in->input)
                                                    - names.begin());
        return {{.name = "Input",
                 .choices = names,
                 .value = place,
                 .choose = [this, id, target, names](std::size_t chosen) {
                     return change_kind<engine::HardwareCvIn>(
                         target, id, "Change Hardware CV In", {},
                         [&](engine::HardwareCvIn& changed) {
                             changed.input = names.at(chosen);
                             return std::string();
                         });
                 }}};
    }
    if (const engine::StepSequencer* const sequencer = module.step_sequencer()) {
        Choice steps{.name = "Steps",
                     .value = static_cast<std::size_t>(sequencer->count - 1),
                     .choose = [this, id, target](std::size_t chosen) {
                         return set_step_count(target, id,
                                                           static_cast<int>(chosen) + 1);
                     }};
        for (int count = 1; count <= engine::StepSequencer::max_steps; ++count) {
            steps.choices.push_back(std::to_string(count));
        }
        return {std::move(steps)};
    }
    if (const engine::Follower* const follower = module.follower()) {
        Choice follows{.name = "Follows"};
        std::vector<std::optional<engine::TrackId>> tracks;
        if (target.track) {
            follows.choices.emplace_back("Own track");
            tracks.emplace_back(std::nullopt);
        }
        follows.choices.emplace_back("Main");
        tracks.emplace_back(engine::main_track);
        for (const engine::Track& track : session_.project().tracks()) {
            follows.choices.push_back(track.name);
            tracks.emplace_back(track.id);
        }
        const auto place = std::ranges::find(tracks, follower->source);
        follows.value =
            place != tracks.end() ? static_cast<std::size_t>(place - tracks.begin()) : 0;
        follows.choose = [this, id, target, tracks](std::size_t chosen) {
            return set_follower_source(target, id, tracks.at(chosen));
        };
        return {std::move(follows),
                {.name = "Tap Point",
                 .choices = {"Before effects", "After effects", "After volume and pan"},
                 .value = static_cast<std::size_t>(follower->tap),
                 .choose = [this, id, target](std::size_t chosen) {
                     return set_follower_tap(
                         target, id, static_cast<engine::TapPoint>(chosen));
                 }}};
    }
    return {};
}

ModulationModel::Target ModulationModel::target_of(engine::ModulatorId id) const
{
    const engine::ModulatorOwner owner = session_.project().find_modulator(id) != nullptr
                                             ? session_.project().modulator_owner(id)
                                             : engine::ModulatorOwner{};
    return {.project = session_.generation(), .track = owner.track, .stack = owner.stack};
}

std::string ModulationModel::kind_name(engine::ModulatorId id) const
{
    const engine::Modulator* const modulator = session_.project().find_modulator(id);
    return modulator != nullptr ? engine::modulator_kind_name(modulator->kind) : "LFO";
}

template <class Kind, class Change>
std::string ModulationModel::change_kind(const Target& target, engine::ModulatorId id,
                                         EditName name, Gesture gesture, Change&& change)
{
    return change_modulator(target, id, std::move(name), gesture,
                            [&](engine::Modulator& modulator) -> std::string {
                                Kind* const kind = std::get_if<Kind>(&modulator.kind);
                                return kind != nullptr ? std::forward<Change>(change)(*kind)
                                                       : std::string(is_not<Kind>());
                            });
}

std::string ModulationModel::set_lfo_times_ten(const Target& target, engine::ModulatorId id,
                                               bool times_ten)
{
    return change_kind<engine::Lfo>(target, id, played("Change LFO Rate Range"), {}, [&](engine::Lfo& lfo) -> std::string {
        if (times_ten != lfo.on_times_ten()) {
            constexpr double factor = engine::Lfo::times_ten_factor;
            const ControlSpec control = rate_control(times_ten);
            lfo.rate_hz = std::clamp(times_ten ? lfo.rate_hz * factor : lfo.rate_hz / factor,
                                     control.min, control.max);
            lfo.times_ten = times_ten;
        }
        return {};
    });
}

std::string ModulationModel::retrigger_lfo(const Target& target, engine::ModulatorId id)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    const engine::Lfo* const lfo = session_.project().modulator(id).lfo();
    if (lfo == nullptr) {
        return is_not<engine::Lfo>();
    }
    if (lfo->synced) {
        return "A synced LFO follows the transport.";
    }
    return engine_.retrigger_lfo(id) ? std::string{} : could_not;
}

std::string ModulationModel::set_step_count(const Target& target, engine::ModulatorId id,
                                            int count)
{
    return change_kind<engine::StepSequencer>(target, id, played("Change Sequencer Steps"), {},
                            [&](engine::StepSequencer& sequencer) -> std::string {
                                // The steps beyond it stay in the array, which
                                // the document does not keep.
                                sequencer.count =
                                    std::clamp(count, 1, engine::StepSequencer::max_steps);
                                return {};
                            });
}

std::string ModulationModel::set_step(const Target& target, engine::ModulatorId id, int step,
                                      double value, Gesture gesture)
{
    return change_kind<engine::StepSequencer>(target, id, played("Change Sequencer Step"), gesture,
                            [&](engine::StepSequencer& sequencer) -> std::string {
                                if (step < 0 || step >= sequencer.count) {
                                    return "That step is not there.";
                                }
                                if (std::isnan(value)) {
                                    return could_not;
                                }
                                const ControlSpec control = step_control();
                                sequencer.steps[static_cast<std::size_t>(step)] =
                                    std::clamp(value, control.min, control.max) / 100.0;
                                return {};
                            });
}

std::string ModulationModel::shift_steps(const Target& target, engine::ModulatorId id, int by)
{
    return change_kind<engine::StepSequencer>(target, id, played(by < 0 ? "Shift Steps Left" : "Shift Steps Right"), {},
                            [&](engine::StepSequencer& sequencer) -> std::string {
                                const int count = sequencer.count;
                                const int places = ((by % count) + count) % count;
                                const auto shift = [&](auto& of_each) {
                                    const auto first = of_each.begin();
                                    std::rotate(first, first + (count - places), first + count);
                                };
                                shift(sequencer.steps);
                                shift(sequencer.gates);
                                return {};
                            });
}

ControlSpec ModulationModel::step_control()
{
    return {.min = -100.0, .max = 100.0, .default_value = 0.0, .unit = "%", .decimals = 0};
}

std::string ModulationModel::direction_name(engine::StepDirection direction)
{
    switch (direction) {
    case engine::StepDirection::forward: return "Forward";
    case engine::StepDirection::backward: return "Backward";
    case engine::StepDirection::there_and_back: return "There and back";
    case engine::StepDirection::random_order: break;
    }
    return "Random";
}

std::string ModulationModel::reseed(const Target& target, engine::ModulatorId id)
{
    return change_kind<engine::RandomModulator>(target, id, played("Reseed Random"), {},
                         [&](engine::RandomModulator& random) -> std::string {
                             // Drawn, not counted, so that reseeding after an undo
                             // does not bring back the one just undone.
                             std::random_device device;
                             std::uniform_int_distribution<int> any(
                                 0, engine::RandomModulator::max_sequence);
                             const int before = random.sequence;
                             while (random.sequence == before) {
                                 random.sequence = any(device);
                             }
                             return {};
                         });
}

bool ModulationModel::uses(engine::RandomAlgorithm algorithm, std::size_t setting) noexcept
{
    using enum engine::RandomAlgorithm;
    switch (setting) {
    case engine::RandomSetting::glide: return engine::moves_in_steps(algorithm);
    case engine::RandomSetting::step_size: return algorithm == wander;
    case engine::RandomSetting::values: return algorithm == shuffle || algorithm == loop;
    case engine::RandomSetting::change: return algorithm == loop;
    case engine::RandomSetting::density: return algorithm == bursts;
    default: return true;
    }
}

// ---- Clip Modulation -------------------------------------------------------------

bool ModulationModel::takes_clip_modulation(const Target& target) const
{
    if (find(target) == nullptr || !target.track || target.stack
        || *target.track == engine::main_track) {
        return false;
    }
    return !engine::sums_tracks(session_.project().track(*target.track).kind);
}

bool ModulationModel::can_add_clip_modulation(const Target& target) const
{
    return takes_clip_modulation(target)
           && session_.project().can_add_clip_modulation(*target.track);
}

// ---- Followers -------------------------------------------------------------------

std::string ModulationModel::set_follower_source(const Target& target, engine::ModulatorId id,
                                                 std::optional<engine::TrackId> source)
{
    if (source && *source != engine::main_track
        && std::ranges::find(session_.project().tracks(), *source, &engine::Track::id)
               == session_.project().tracks().end()) {
        return track_gone;
    }
    return change_modulator(target, id, played("Change What It Follows"), {},
                            [&](engine::Modulator& modulator) -> std::string {
                                engine::Follower* const follower = modulator.follower();
                                if (follower == nullptr) {
                                    return is_not<engine::Follower>();
                                }
                                follower->source = source;
                                return {};
                            });
}

std::string ModulationModel::set_follower_tap(const Target& target, engine::ModulatorId id,
                                              engine::TapPoint tap)
{
    return change_modulator(target, id, played("Change Follower Tap Point"), {},
                            [&](engine::Modulator& modulator) -> std::string {
                                engine::Follower* const follower = modulator.follower();
                                if (follower == nullptr) {
                                    return is_not<engine::Follower>();
                                }
                                follower->tap = tap;
                                return {};
                            });
}

// ---- Modulators -----------------------------------------------------------------

ModulationModel::Triggers ModulationModel::triggers(engine::ModulatorId id) const
{
    const Target target = target_of(id);
    const auto notes_of = [](const engine::Track& track) {
        return engine::NoteValueSource{.track = track.id, .value = engine::NoteValue::gate};
    };
    std::vector<TriggerView> triggers;
    const engine::Project& project = session_.project();
    const engine::Track* const own =
        target.track ? track_of(project, *target.track) : nullptr;
    if (own != nullptr && own->kind == engine::TrackKind::midi) {
        triggers.push_back({notes_of(*own), "Notes"});
    }
    if (own != nullptr && project.has(engine::LaunchSource{own->id})) {
        triggers.push_back({engine::LaunchSource{own->id}, "Launches"});
    }
    for (const engine::Track& track : project.tracks()) {
        if (&track == own) {
            continue;
        }
        if (track.kind == engine::TrackKind::midi) {
            triggers.push_back({notes_of(track), "Notes of " + track.name});
        }
        if (project.has(engine::LaunchSource{track.id})) {
            triggers.push_back({engine::LaunchSource{track.id}, "Launches on " + track.name});
        }
    }
    // The effects that are gates (GAT-3), of any track.
    const auto add_gates = [&](const engine::Track& track) {
        for (const engine::EffectDevice* const effect :
             track.devices_of<engine::EffectDevice>()) {
            if (effect->effect == engine::EffectKind::gate) {
                triggers.push_back({engine::OpenGateSource{effect->id},
                                    open_gate_name(project, effect->id)});
            }
        }
    };
    std::ranges::for_each(project.tracks(), add_gates);
    add_gates(project.main());
    triggers.push_back({engine::TransportSource{}, "Transport"});
    // The other modules here, and the Project's.
    const auto add = [&](const std::vector<engine::Modulator>& modulators) {
        for (const engine::Modulator& modulator : modulators) {
            for (std::size_t n = 0; modulator.id != id && n < engine::output_count(modulator.kind);
                 ++n) {
                const engine::ModuleOutput output(modulator.id, n);
                triggers.push_back({output, full_name(project, output)});
            }
        }
    };
    if (target.track) {
        engine::for_each_modulators(own != nullptr ? *own : project.main(),
                                    [&](const auto& modulators, const auto&) { add(modulators); });
    }
    add(project.modulators());
    triggers.push_back({std::nullopt, "By hand"});
    // What it is started by now is among them, whatever it is.
    const std::vector<engine::ModulationSource> gates = project.gates_into(id);
    const auto by = gates.empty() ? std::nullopt : std::optional(gates.front());
    if (std::ranges::find(triggers, by, &TriggerView::trigger) == triggers.end()) {
        triggers.push_back({by, full_name(project, *by)});
    }
    const auto now = std::ranges::find(triggers, by, &TriggerView::trigger) - triggers.begin();
    return {.all = std::move(triggers), .now = static_cast<std::size_t>(now)};
}

std::string ModulationModel::set_trigger(const Target& target, engine::ModulatorId id,
                                         const std::optional<engine::ModulationSource>& trigger)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    const std::vector<TriggerView> choices = triggers(id).all;
    if (std::ranges::find(choices, trigger, &TriggerView::trigger) == choices.end()) {
        const auto* const notes = trigger ? std::get_if<engine::NoteValueSource>(&*trigger) : nullptr;
        const auto* const launches = trigger ? std::get_if<engine::LaunchSource>(&*trigger) : nullptr;
        const auto gone = [&](const auto* source) {
            return source != nullptr && track_of(session_.project(), source->track) == nullptr;
        };
        return gone(notes) || gone(launches) ? std::string(track_gone)
               : notes != nullptr ? std::string("Only a MIDI Track has notes to start it.")
                                  : std::string(could_not);
    }
    return edit(played("Change " + kind_name(id) + " Trigger"), [&]() -> std::string {
        session_.project().set_gate(id, trigger);
        return {};
    });
}

std::string ModulationModel::press(const Target& target, engine::ModulatorId id, bool held)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    return engine_.retrigger(id, held) ? std::string{} : could_not;
}


std::string ModulationModel::rename_modulator(const Target& target, engine::ModulatorId id,
                                              const std::string& name)
{
    return change_modulator(target, id, "Rename " + kind_name(id), {},
                            [&](engine::Modulator& modulator) -> std::string {
                                if (name.empty()) {
                                    return "It needs a name.";
                                }
                                modulator.name = name;
                                return {};
                            });
}

std::string ModulationModel::set_modulator_colour(const Target& target, engine::ModulatorId id,
                                                  std::optional<engine::Colour> colour)
{
    return change_modulator(target, id, "Change " + kind_name(id) + " Colour", {},
                            [&](engine::Modulator& modulator) -> std::string {
                                modulator.colour = colour;
                                return {};
                            });
}

std::string ModulationModel::set_modulator_on(const Target& target, engine::ModulatorId id,
                                              bool on)
{
    return change_modulator(target, id, played("Switch " + kind_name(id) + (on ? " On" : " Off")), {},
                            [&](engine::Modulator& modulator) -> std::string {
                                modulator.on = on;
                                return {};
                            });
}

bool ModulationModel::mono(const engine::ModulationSource& source,
                           const engine::ModulationDestination& destination) const
{
    return std::holds_alternative<engine::ModuleOutput>(source)
           && voices_text(session_.project(), engine_, source, destination) == "Mono";
}

std::string ModulationModel::set_per_voice(const Target& target, engine::ModulatorId id,
                                           bool per_voice)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    if (!session_.project().can_be_per_voice(id)) {
        return "Only on a MIDI Track is there a voice for each note.";
    }
    if (const auto refused =
            per_voice ? session_.project().per_voice_refusal(id) : std::nullopt) {
        return *refused;
    }
    return edit(played("Change " + kind_name(id) + " Per Voice"), [&]() -> std::string {
        session_.project().set_per_voice(id, per_voice);
        return {};
    });
}

std::string ModulationModel::duplicate_modulator(const Target& target, engine::ModulatorId id,
                                                 bool with_amounts)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    if (session_.project().modulator(id).of_clips() && !can_add_clip_modulation(target)) {
        return enough_clip_modulation;
    }
    return edit("Duplicate " + kind_name(id) + (with_amounts ? " with Mappings" : ""),
                [&]() -> std::string {
                    select(session_.project().duplicate_modulator(id, with_amounts));
                    return {};
                });
}

std::string ModulationModel::move_modulator(const Target& target, engine::ModulatorId id,
                                            const Target& to)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    if (find(to) == nullptr) {
        return track_gone;
    }
    if (to == target) {
        return {};
    }
    if (session_.project().modulator(id).of_clips()) {
        return "Clip Modulation stays on its track, whose clips have its curves.";
    }
    return edit("Move " + kind_name(id), [&]() -> std::string {
        session_.project().move_modulator(id, to.owner());
        return {};
    });
}

// ---- Macros -------------------------------------------------------------------

ModulationModel::MacroView ModulationModel::macro_view(const engine::Track& track,
                                                       const engine::StackDevice& stack,
                                                       std::size_t place) const
{
    const engine::Project& project = session_.project();
    const engine::Macro& macro = stack.macros[place];
    std::string name = macro.name;
    if (name.empty()) {
        const auto first = std::ranges::find(project.amounts(),
                                             engine::ModulationSource{macro.id},
                                             &engine::ModulationAmount::source);
        if (first != project.amounts().end()) {
            // Without its track, where that is this one.
            name = destination_name(first->destination);
            const std::string own = track.name + ": ";
            if (name.size() > own.size() && name.starts_with(own)) {
                name.erase(0, own.size());
            }
        } else {
            name = "Macro " + std::to_string(place + 1);
        }
    }
    return {.id = macro.id,
            .name = std::move(name),
            .own_name = macro.name,
            .colour = macro.colour,
            .value = 100.0 * macro.value,
            .default_value = 100.0 * macro.default_value,
            .modulation =
                control_modulation(project, engine_, engine::MacroDestination{macro.id})};
}

std::vector<ModulationModel::MacroView> ModulationModel::strip_macros(engine::TrackId id) const
{
    std::vector<MacroView> macros;
    const engine::Project& project = session_.project();
    const engine::Track* const track = track_of(project, id);
    if (track == nullptr) {
        return macros;
    }
    for (const engine::Device& device : track->devices) {
        const auto* const stack = std::get_if<engine::StackDevice>(&device);
        if (stack == nullptr) {
            continue;
        }
        for (std::size_t n = 0; n < stack->macros.size(); ++n) {
            if (std::ranges::count(project.amounts(),
                                   engine::ModulationSource{stack->macros[n].id},
                                   &engine::ModulationAmount::source)
                > 0) {
                macros.push_back(macro_view(*track, *stack, n));
            }
        }
        break;
    }
    return macros;
}

std::vector<ModulationModel::MacroView> ModulationModel::macros_of(engine::TrackId id,
                                                                   engine::DeviceId stack_id) const
{
    std::vector<MacroView> macros;
    const engine::Track* const track = track_of(session_.project(), id);
    if (track == nullptr) {
        return macros;
    }
    for (const engine::StackDevice* const stack : track->devices_of<engine::StackDevice>()) {
        if (stack->id == stack_id) {
            for (std::size_t n = 0; n < stack->macros.size(); ++n) {
                macros.push_back(macro_view(*track, *stack, n));
            }
        }
    }
    return macros;
}

ControlSpec ModulationModel::macro_control(double default_value)
{
    return {.min = 0.0,
            .max = 100.0,
            .default_value = default_value,
            .unit = "%",
            .decimals = 1};
}

template <class Change>
std::string ModulationModel::change_macro(engine::MacroId id, EditName name, Gesture gesture,
                                          Delivery delivery, Change&& change)
{
    const engine::Macro* const now = session_.project().macro(id);
    if (now == nullptr) {
        return macro_gone;
    }
    engine::Macro changed = *now;
    std::forward<Change>(change)(changed);
    if (changed == *now) {
        return {};
    }
    return edit(
        std::move(name),
        [&]() -> std::string {
            session_.project().set_macro(changed);
            return {};
        },
        gesture, delivery);
}

std::string ModulationModel::set_macro_value(engine::MacroId macro, double value, Gesture gesture)
{
    if (take_over(session_.project(), engine_, engine::MacroDestination{macro},
                  std::clamp(value / 100.0, 0.0, 1.0))) {
        return {};
    }
    return change_macro(macro, played("Change Macro"), gesture, Delivery::mixer(),
                        [value](engine::Macro& changed) {
                            if (!std::isnan(value)) {
                                changed.value = std::clamp(value / 100.0, 0.0, 1.0);
                            }
                        });
}

std::string ModulationModel::rename_macro(engine::MacroId macro, const std::string& name)
{
    return change_macro(macro, "Rename Macro", {}, {},
                        [&name](engine::Macro& changed) { changed.name = name; });
}

std::string ModulationModel::set_macro_colour(engine::MacroId macro,
                                              std::optional<engine::Colour> colour)
{
    return change_macro(macro, "Change Macro Colour", {}, {},
                        [colour](engine::Macro& changed) { changed.colour = colour; });
}

std::string ModulationModel::set_macro_default(engine::MacroId macro)
{
    return change_macro(macro, "Set Macro Default", {}, {}, [](engine::Macro& changed) {
        changed.default_value = changed.value;
    });
}

std::string ModulationModel::add_macro(engine::DeviceId stack)
{
    const engine::Track* const track = session_.project().track_with(stack);
    const auto* const found =
        track != nullptr ? track->device<engine::StackDevice>(stack) : nullptr;
    if (found == nullptr) {
        return device_gone;
    }
    if (found->macros.size() >= engine::Macro::max_count) {
        return "A Stack has at most 16 Macros.";
    }
    return edit("Add Macro", [&]() -> std::string {
        select(session_.project().add_macro(track->id, stack));
        return {};
    });
}

std::string ModulationModel::remove_macro(engine::MacroId macro)
{
    if (session_.project().macro(macro) == nullptr) {
        return macro_gone;
    }
    return edit("Remove Macro", [&]() -> std::string {
        session_.project().remove_macro(macro);
        if (mapping_ && mapping_->source == engine::ModulationSource{macro}) {
            mapping_.reset();
        }
        return {};
    });
}

std::string ModulationModel::click_macro(engine::MacroId macro)
{
    return click(engine::MacroDestination{macro});
}

// ---- Mapping ------------------------------------------------------------------

void ModulationModel::start_mapping(const engine::ModulationSource& source)
{
    select(source);
    if (!session_.editor().holds_back()) {
        mapping_ = Picked{session_.generation(), source};
    }
}

std::string ModulationModel::map_strength(const engine::ModulationSource& source,
                                          engine::AmountId amount)
{
    const std::optional<Picked> waited = std::exchange(mapping_, Picked{session_.generation(), source});
    std::string said = click_amount(amount);
    mapping_ = waited;
    return said;
}

bool ModulationModel::source_waits() const
{
    return mapping_ && has(*mapping_);
}

std::string ModulationModel::click_track_volume(engine::TrackId track)
{
    return map_to(engine::TrackVolumeDestination{track}, track_gone);
}

std::string ModulationModel::click_main_volume()
{
    return map_to(engine::MainVolumeDestination{}, could_not);
}

std::string ModulationModel::click_crossfader()
{
    return map_to(engine::CrossfaderDestination{}, could_not);
}

std::string ModulationModel::click_track_pan(engine::TrackId track)
{
    return map_to(engine::TrackPanDestination{track}, track_gone);
}

std::string ModulationModel::click_track_mute(engine::TrackId track)
{
    return map_to(engine::TrackMuteDestination{track}, track_gone);
}

std::string ModulationModel::click_track_send(engine::TrackId track, engine::TrackId to)
{
    return map_to(engine::SendLevelDestination{track, to}, track_gone);
}

std::string ModulationModel::click_layer_setting(engine::LayerId layer,
                                                 engine::LayerSetting setting)
{
    return map_to(engine::LayerSettingDestination{layer, setting},
                  "That Layer is no longer in the Project.");
}

std::string ModulationModel::click_layer_selector(engine::DeviceId stack)
{
    return map_to(engine::LayerSelectorDestination{stack}, device_gone);
}

std::string ModulationModel::click_cv_level(engine::DeviceId device)
{
    return map_to(engine::CvLevelDestination{device}, device_gone);
}

std::string ModulationModel::click_effect_setting(engine::DeviceId device, std::size_t setting)
{
    return map_to(engine::EffectSettingDestination{device, setting}, device_gone);
}

std::string ModulationModel::click_voice_pitch(engine::DeviceId device, std::size_t voice)
{
    return map_to(engine::VoicePitchDestination{device, voice}, voice_gone);
}

std::string ModulationModel::click_plugin_parameter(engine::DeviceId device,
                                                    std::uint32_t parameter)
{
    return click(engine::PluginParameterDestination{device, parameter});
}

void ModulationModel::release(const engine::ModulationDestination& destination)
{
    engine_.controllers().release(destination);
}

void ModulationModel::release_all()
{
    engine_.release_all();
}

bool ModulationModel::holds_any() const
{
    const engine::TransportState transport = engine_.transport().state();
    return !engine_.controllers().all_held().empty() || transport.tempo_held
           || transport.time_signature_held;
}

ParameterSource ModulationModel::parameter_source()
{
    ParameterSource source = parameters_of(engine_.plugins());
    source.edit = [this](engine::DeviceId device, std::uint32_t parameter, double value,
                         Gesture gesture) {
        return session_.editor().set_plugin_parameter(device, parameter, value, gesture);
    };
    source.take_over = [this](engine::DeviceId device, std::uint32_t parameter, double value) {
        return take_over(session_.project(), engine_,
                         engine::PluginParameterDestination{device, parameter}, value);
    };
    source.modulation = [this](engine::DeviceId device, std::uint32_t parameter) {
        return control_modulation(session_.project(), engine_,
                                  engine::PluginParameterDestination{device, parameter});
    };
    source.mapping = [this] { return mapping(); };
    source.mapped_voices = [this](engine::DeviceId device, std::uint32_t parameter) {
        return mapped_voices(engine::PluginParameterDestination{device, parameter});
    };
    source.map = [this](engine::DeviceId device, std::uint32_t parameter) {
        return click_plugin_parameter(device, parameter);
    };
    source.panel = [this](engine::DeviceId device) {
        const engine::Track* const track = session_.project().track_with(device);
        const auto* const plugin =
            track != nullptr ? track->device<engine::PluginDevice>(device) : nullptr;
        return plugin != nullptr ? plugin->panel : std::vector<std::uint32_t>{};
    };
    source.set_panel = [this](engine::DeviceId device, const std::vector<std::uint32_t>& ids) {
        const engine::Track* const track = session_.project().track_with(device);
        if (track == nullptr || track->device<engine::PluginDevice>(device) == nullptr) {
            return std::string("That plugin is no longer in the Project.");
        }
        session_.editor().edit("Choose Parameters", [&] {
            session_.project().change_device<engine::PluginDevice>(
                track->id, device, [&](engine::PluginDevice& plugin) { plugin.panel = ids; });
        });
        return std::string();
    };
    source.touched = [this] {
        return ParameterSource::Touch{.count = session_.touches(),
                                      .parameter = session_.touched()};
    };
    return source;
}

std::string ModulationModel::click_amount(engine::AmountId id)
{
    return click(engine::AmountDestination{id});
}

std::string ModulationModel::refusal(const engine::ModulationSource& source,
                                     const engine::ModulationDestination& destination) const
{
    const engine::Project& project = session_.project();
    if (const auto* const macro = std::get_if<engine::MacroDestination>(&destination);
        macro != nullptr && source == engine::ModulationSource{macro->macro}) {
        return "A Macro cannot drive itself.";
    }
    if (const auto* const strength = std::get_if<engine::AmountDestination>(&destination)) {
        const engine::ModulationAmount* const amount = find(strength->amount);
        if (amount != nullptr && amount->mode != engine::ModulationMode::offset) {
            return no_strength;
        }
    }
    if (const auto* const plugin = std::get_if<engine::PluginParameterDestination>(&destination);
        plugin != nullptr && project.has(destination)) {
        const auto found = engine_.plugins().parameter(plugin->device, plugin->parameter);
        if (!found || !engine::is_destination(*found)) {
            return found ? "That parameter cannot be modulated."
                         : "The plugin has no such parameter, or is not loaded.";
        }
    }
    return {};
}

std::string ModulationModel::click(const engine::ModulationDestination& destination)
{
    if (source_waits()) {
        if (std::string refused = refusal(mapping_->source, destination); !refused.empty()) {
            mapping_.reset();
            return refused;
        }
    }
    return map_to(destination, gone_text(destination));
}

std::string ModulationModel::map(const engine::ModulationSource& source,
                                 const engine::ModulationDestination& destination)
{
    mapping_ = Picked{session_.generation(), source};
    return click(destination);
}

std::optional<engine::ModulationSource> ModulationModel::selected() const
{
    return selected_ && has(*selected_) ? std::optional(selected_->source) : std::nullopt;
}

std::string ModulationModel::move_refusal(engine::AmountId id,
                                          const engine::ModulationDestination& destination) const
{
    const engine::ModulationAmount* const amount = find(id);
    if (amount == nullptr) {
        return amount_gone;
    }
    const engine::Project& project = session_.project();
    if (!project.has(destination)) {
        return gone_text(destination);
    }
    if (amount->destination == destination) {
        return {};
    }
    if (destination == engine::ModulationDestination{engine::AmountDestination{id}}) {
        return "A mapping cannot move its own strength.";
    }
    if (std::string refused = refusal(amount->source, destination); !refused.empty()) {
        return refused;
    }
    if (amount->mode == engine::ModulationMode::range) {
        if (project.amounts_to(destination).range) {
            return second_range;
        }
        if (!reach_of(amount->destination) || !reach_of(destination)) {
            return not_loaded;
        }
    }
    return {};
}

std::string ModulationModel::move_amount(engine::AmountId id,
                                         const engine::ModulationDestination& destination)
{
    if (std::string refused = move_refusal(id, destination); !refused.empty()) {
        return refused;
    }
    const engine::ModulationAmount* const amount = find(id);
    if (amount->destination == destination) {
        return {};
    }
    double low = 0.0;
    double high = 0.0;
    if (amount->mode == engine::ModulationMode::range) {
        const std::optional<Reach> from = reach_of(amount->destination);
        const std::optional<Reach> to = reach_of(destination);
        // As far along the way of the other control.
        const auto moved = [&](double end) {
            return to->range.setting_at(
                std::clamp(from->range.travel_of_setting(end), 0.0, 1.0));
        };
        low = moved(amount->minimum);
        high = moved(amount->maximum);
    }
    return edit("Move Mapping", [&]() -> std::string {
        session_.project().move_amount(id, destination, low, high);
        return {};
    });
}

std::vector<ModulationModel::CableView> ModulationModel::cables() const
{
    std::vector<CableView> all;
    const engine::Project& project = session_.project();
    for (const engine::ModulationAmount& amount : project.amounts()) {
        all.push_back({.amount = amount.id,
                       .source = amount.source,
                       .destination = amount.destination,
                       .kind = source_kind(project, amount.source),
                       .tag = project.tag_of(amount.source)});
    }
    return all;
}

std::string ModulationModel::map_to(const engine::ModulationDestination& destination,
                                    const char* gone)
{
    if (!mapping_) {
        if (picks_) {
            return picks_(destination);
        }
        return "Pick a modulator to map first.";
    }
    const Picked picked = *mapping_;
    mapping_.reset();
    if (!has(picked)) {
        return std::holds_alternative<engine::ModuleOutput>(picked.source) ? lfo_gone
               : std::holds_alternative<engine::MacroId>(picked.source)   ? macro_gone
                                                                          : voice_gone;
    }
    if (!session_.project().has(destination)) {
        return gone;
    }
    const std::optional<Reach> reach = reach_of(destination);
    if (const auto* const macro = std::get_if<engine::MacroId>(&picked.source)) {
        // A Range mapping over all the Destination has (MAC-3).
        if (!reach) {
            return not_loaded;
        }
        if (session_.project().amounts_to(destination).range) {
            return second_range;
        }
        return edit("Map Macro", [&]() -> std::string {
            engine::Project& project = session_.project();
            // Its first moves it to where the Destination is, which then stays there;
            // unless something else drives the Macro.
            const bool first = std::ranges::count(project.amounts(), picked.source,
                                                  &engine::ModulationAmount::source)
                               == 0;
            if (first && !project.amounts_to(engine::MacroDestination{*macro}).range) {
                engine::Macro moved = *project.macro(*macro);
                moved.value =
                    std::clamp(reach->range.travel_of_setting(reach->setting), 0.0, 1.0);
                project.set_macro(moved);
            }
            const engine::AmountId amount = project.add_offset(picked.source, destination, 1.0);
            project.set_amount_range(amount, reach->range.setting_at(0.0),
                                     reach->range.setting_at(1.0));
            return {};
        });
    }
    // Into a module the volts go as they are (TOOL-2).
    const double strength = first_strength(destination);
    return edit("Map Modulation", [&]() -> std::string {
        (void)session_.project().add_offset(picked.source, destination, strength);
        return {};
    });
}

// ---- The panel ----------------------------------------------------------------

std::string ModulationModel::set_mode(engine::AmountId id, engine::ModulationMode mode)
{
    const engine::ModulationAmount* const amount = find(id);
    if (amount == nullptr) {
        return amount_gone;
    }
    if (amount->mode == mode) {
        return {};
    }
    const std::optional<Reach> reach = reach_of(amount->destination);
    if (!reach) {
        return not_loaded;
    }
    if (mode == engine::ModulationMode::octaves) {
        if (!reach->range.pitched) {
            return "Only a pitch or a frequency can be moved by 1 V/oct.";
        }
        return edit("Change Mapping to 1 V/oct", [&]() -> std::string {
            session_.project().set_amount_octaves(id);
            return {};
        });
    }
    if (amount->mode == engine::ModulationMode::octaves && mode == engine::ModulationMode::offset) {
        return edit("Change Mapping to Offset", [&]() -> std::string {
            session_.project().set_amount_strength(id, engine::ModulationAmount::default_strength);
            return {};
        });
    }
    const bool one_way = amount->unipolar || session_.project().goes_one_way(amount->source);
    if (mode == engine::ModulationMode::offset) {
        // A bipolar Source moves it that far either way, a unipolar one once. A
        // switch is only moved by more than half of its travel.
        const double strength = (one_way || is_switch(reach->range) ? 1.0 : 0.5)
                                * (reach->range.travel_of_setting(amount->maximum)
                                   - reach->range.travel_of_setting(amount->minimum));
        return edit("Change Mapping to Offset", [&]() -> std::string {
            session_.project().set_amount_strength(
                id, std::clamp(strength, engine::ModulationAmount::min_strength,
                               engine::ModulationAmount::max_strength));
            return {};
        });
    }
    if (session_.project().amounts_to(amount->destination).range) {
        return second_range;
    }
    const double middle = reach->range.travel_of_setting(reach->setting);
    const auto end = [&](double strength) {
        return reach->range.setting_at(std::clamp(middle + strength, 0.0, 1.0));
    };
    return edit("Change Mapping to Range", [&]() -> std::string {
        session_.project().set_amount_range(id, end(one_way ? 0.0 : -amount->strength),
                                            end(amount->strength));
        return {};
    });
}

std::string ModulationModel::set_minimum(engine::AmountId amount, double value, Gesture gesture)
{
    return set_end(amount, &engine::ModulationAmount::minimum, value, gesture);
}

std::string ModulationModel::set_maximum(engine::AmountId amount, double value, Gesture gesture)
{
    return set_end(amount, &engine::ModulationAmount::maximum, value, gesture);
}

std::string ModulationModel::set_end(engine::AmountId id, double engine::ModulationAmount::*end,
                                     double value, Gesture gesture)
{
    const engine::ModulationAmount* const amount = find(id);
    if (amount == nullptr) {
        return amount_gone;
    }
    if (amount->mode != engine::ModulationMode::range) {
        return "That mapping is an Offset: it has a strength, not a range.";
    }
    if (std::isnan(value)) {
        return "That is not a value.";
    }
    const std::optional<Reach> reach = reach_of(amount->destination);
    if (!reach) {
        return not_loaded;
    }
    engine::ModulationAmount changed = *amount;
    changed.*end =
        setting_from_control(session_.project(), amount->destination,
                             std::clamp(value, reach->control.min, reach->control.max));
    return edit(
        played("Change Mapping Range"),
        [&]() -> std::string {
            session_.project().set_amount_range(id, changed.minimum, changed.maximum);
            return {};
        },
        gesture, Delivery::every(drag_interval));
}

std::string ModulationModel::set_strength(engine::AmountId amount, double strength, Gesture gesture)
{
    const engine::ModulationAmount* const found = find(amount);
    if (found == nullptr) {
        return amount_gone;
    }
    if (found->mode != engine::ModulationMode::offset) {
        return no_strength;
    }
    if (std::isnan(strength)) {
        return "That is not a strength.";
    }
    const double clamped = std::clamp(strength, engine::ModulationAmount::min_strength,
                                      engine::ModulationAmount::max_strength);
    if (take_over(session_.project(), engine_, engine::AmountDestination{amount}, clamped)) {
        return {};
    }
    return edit(
        played("Change Modulation Strength"),
        [&]() -> std::string {
            session_.project().set_amount_strength(amount, clamped);
            return {};
        },
        gesture, Delivery::every(drag_interval));
}

std::vector<ModulationModel::Incoming>
ModulationModel::mappings_to(const engine::ModulationDestination& destination) const
{
    std::vector<Incoming> all;
    for (const engine::ModulationAmount& amount : session_.project().amounts()) {
        if (amount.destination == destination) {
            all.push_back(shown(amount, name_of(amount.source)));
        }
    }
    return all;
}

std::vector<ModulationModel::Incoming>
ModulationModel::mappings_from(engine::ModulatorId module) const
{
    std::vector<Incoming> all;
    for (const engine::ModulationAmount& amount : session_.project().amounts()) {
        const auto* const output = std::get_if<engine::ModuleOutput>(&amount.source);
        if (output != nullptr && output->module == module) {
            all.push_back(shown(amount, destination_name(amount.destination)));
        }
    }
    return all;
}

ModulationModel::Incoming ModulationModel::shown(const engine::ModulationAmount& amount,
                                                 std::string name) const
{
    const auto reach = reach_of(amount.destination);
    return {.id = amount.id,
            .kind = kind_of(amount.source),
            .tag = tag_of(amount.source),
            .name = std::move(name),
            .mode = amount.mode,
            .strength = amount.strength,
            .inverted = amount.mode == engine::ModulationMode::range
                            ? amount.maximum < amount.minimum
                            : amount.mode == engine::ModulationMode::offset
                                  && amount.strength < 0.0,
            .pitched = reach && reach->range.pitched};
}

std::string ModulationModel::invert(engine::AmountId id)
{
    const engine::ModulationAmount* const amount = find(id);
    if (amount == nullptr) {
        return amount_gone;
    }
    if (amount->mode == engine::ModulationMode::octaves) {
        return "With 1 V/oct a volt is always an octave up.";
    }
    const engine::ModulationAmount now = *amount;
    return edit("Invert Mapping", [&]() -> std::string {
        if (now.mode == engine::ModulationMode::range) {
            session_.project().set_amount_range(id, now.maximum, now.minimum);
        } else {
            session_.project().set_amount_strength(id, -now.strength);
        }
        return {};
    });
}

double ModulationModel::cv_limit() const
{
    return session_.project().cv_limit();
}

std::string ModulationModel::set_cv_limit(double volts)
{
    if (volts == cv_limit()) {
        return {};
    }
    return edit("Change Limit of CV", [&]() -> std::string {
        session_.project().set_cv_limit(volts);
        return {};
    });
}

std::string ModulationModel::set_curve(engine::AmountId amount, double curve, Gesture gesture)
{
    if (find(amount) == nullptr) {
        return amount_gone;
    }
    if (std::isnan(curve)) {
        return "That is not a curve.";
    }
    const double clamped = std::clamp(curve, engine::ModulationAmount::min_curve,
                                      engine::ModulationAmount::max_curve);
    return edit(
        played("Change Modulation Curve"),
        [&]() -> std::string {
            session_.project().set_amount_curve(amount, clamped);
            return {};
        },
        gesture, Delivery::every(drag_interval));
}

std::string ModulationModel::set_unipolar(engine::AmountId amount, bool unipolar)
{
    const engine::ModulationAmount* const found = find(amount);
    if (found == nullptr) {
        return amount_gone;
    }
    if (found->mode != engine::ModulationMode::offset) {
        return "Only an Offset goes one way or both.";
    }
    if (session_.project().goes_one_way(found->source)) {
        return "That output only ever goes one way.";
    }
    if (found->unipolar == unipolar) {
        return {};
    }
    return edit(unipolar ? "Make Mapping Unipolar" : "Make Mapping Bipolar", [&]() -> std::string {
        session_.project().set_amount_unipolar(amount, unipolar);
        return {};
    });
}

std::string ModulationModel::remove_amount(engine::AmountId amount)
{
    if (find(amount) == nullptr) {
        return amount_gone;
    }
    return edit("Remove Modulation", [&]() -> std::string {
        session_.project().remove_amount(amount);
        return {};
    });
}

ControlSpec ModulationModel::strength_control()
{
    return {.min = control_from_strength(engine::ModulationAmount::min_strength),
            .max = control_from_strength(engine::ModulationAmount::max_strength),
            .default_value = control_from_strength(engine::ModulationAmount::default_strength),
            .unit = "%",
            .decimals = 1};
}

ControlSpec ModulationModel::added_pitch_control()
{
    return {.min = -engine::VoicePitchDestination::max_semitones,
            .max = engine::VoicePitchDestination::max_semitones,
            .default_value = 0.0,
            .unit = "st",
            .decimals = 2};
}

ControlSpec ModulationModel::curve_control()
{
    return {.min = control_from_curve(engine::ModulationAmount::min_curve),
            .max = control_from_curve(engine::ModulationAmount::max_curve),
            .default_value = 0.0,
            .unit = "%",
            .decimals = 0};
}

ControlSpec ModulationModel::rate_control(bool times_ten)
{
    const double factor = times_ten ? engine::Lfo::times_ten_factor : 1.0;
    return {.min = engine::Lfo::min_rate_hz * factor,
            .max = engine::Lfo::max_rate_hz * factor,
            .default_value = engine::Lfo::default_rate_hz * factor,
            .unit = "Hz",
            .decimals = 2};
}

std::string ModulationModel::waveform_name(engine::LfoWaveform waveform)
{
    using enum engine::LfoWaveform;
    switch (waveform) {
    case sine: return "Sine";
    case triangle: return "Triangle";
    case ramp_up: return "Ramp up";
    case ramp_down: return "Ramp down";
    case square: return "Square";
    case random: break;
    }
    return "Random";
}

} // namespace evenflow::app
