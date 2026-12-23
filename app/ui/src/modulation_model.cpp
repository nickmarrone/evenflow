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
const char* const enough_clip_modulation = "A track has at most 8 Clip Modulation Sources.";
const char* const device_gone = "That device is no longer in the Project.";
const char* const lfo_gone = "That Modulator is no longer in the Project.";
const char* const not_lfo = "That Modulator is not an LFO.";
const char* const not_envelope = "That Modulator is not an envelope.";
const char* const not_sequencer = "That Modulator is not a step sequencer.";
const char* const not_random = "That Modulator is not a random one.";
const char* const not_follower = "That Modulator is not a follower.";
const char* const voice_gone = "That voice is no longer in the Project.";
const char* const macro_gone = "That Macro is no longer in the Project.";
const char* const amount_gone = "That mapping is no longer in the Project.";
const char* const second_range = "That parameter has a Range mapping already.";
const char* const no_strength =
    "That mapping is a Range mapping: it has a range, not a strength.";
const char* const not_loaded = "The plugin is not loaded, so its range is not known.";
const char* const could_not = "That could not be done.";

const char* gone_text(const engine::ModulationDestination& destination)
{
    struct Text {
        const char* operator()(const engine::MainVolumeDestination&) const { return could_not; }
        const char* operator()(const engine::TrackVolumeDestination&) const { return track_gone; }
        const char* operator()(const engine::TrackPanDestination&) const { return track_gone; }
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

// Where the Modulator, an LFO, has a setting, any but Steps: Level and Bias are
// the Modulator's, the others its LFO's.
template <class Modulator>
auto& field_of(Modulator& modulator, ModulationModel::LfoSetting setting) noexcept
{
    using enum ModulationModel::LfoSetting;
    auto& lfo = *modulator.lfo();
    switch (setting) {
    case jitter: return lfo.jitter;
    case smooth: return lfo.smooth;
    case level: return modulator.level;
    case bias: return modulator.bias;
    case phase: return lfo.phase_degrees;
    case shape:
    case steps: break;
    }
    return lfo.shape;
}

// How many of its control's units are 1 of the setting: most are in percent.
double units_of(ModulationModel::LfoSetting setting) noexcept
{
    return setting == ModulationModel::LfoSetting::phase ? 1.0 : 100.0;
}


// How many of its control's units are 1 of an envelope's setting: seconds for
// its times, percent for the rest.
double envelope_units_of(ModulationModel::EnvelopeSetting setting) noexcept
{
    using enum ModulationModel::EnvelopeSetting;
    switch (setting) {
    case delay:
    case attack:
    case hold:
    case decay:
    case release: return 1.0;
    case sustain:
    case attack_curve:
    case decay_curve:
    case release_curve:
    case velocity:
    case level:
    case bias: break;
    }
    return 100.0;
}

// Where the Modulator, an envelope, has a setting.
template <class Modulator>
auto& envelope_field_of(Modulator& modulator, ModulationModel::EnvelopeSetting setting) noexcept
{
    using enum ModulationModel::EnvelopeSetting;
    auto& envelope = *modulator.envelope();
    switch (setting) {
    case delay: return envelope.delay_s;
    case attack: return envelope.attack_s;
    case hold: return envelope.hold_s;
    case decay: return envelope.decay_s;
    case sustain: return envelope.sustain;
    case release: return envelope.release_s;
    case attack_curve: return envelope.attack_curve;
    case decay_curve: return envelope.decay_curve;
    case release_curve: return envelope.release_curve;
    case velocity: return envelope.velocity;
    case level: return modulator.level;
    case bias: break;
    }
    return modulator.bias;
}

// How many of its control's units are 1 of a step sequencer's setting: Hz for
// its rate, percent for the rest.
double sequencer_units_of(ModulationModel::SequencerSetting setting) noexcept
{
    return setting == ModulationModel::SequencerSetting::rate ? 1.0 : 100.0;
}

// Where the Modulator, a step sequencer, has a setting.
template <class Modulator>
auto& sequencer_field_of(Modulator& modulator, ModulationModel::SequencerSetting setting) noexcept
{
    using enum ModulationModel::SequencerSetting;
    auto& sequencer = *modulator.step_sequencer();
    switch (setting) {
    case rate: return sequencer.rate_hz;
    case glide: return sequencer.glide;
    case randomness: return sequencer.randomness;
    case level: return modulator.level;
    case bias: break;
    }
    return modulator.bias;
}

// The same for a random Modulator's.
double random_units_of(ModulationModel::RandomSetting setting) noexcept
{
    return setting == ModulationModel::RandomSetting::rate ? 1.0 : 100.0;
}

template <class Modulator>
auto& random_field_of(Modulator& modulator, ModulationModel::RandomSetting setting) noexcept
{
    using enum ModulationModel::RandomSetting;
    auto& random = *modulator.random();
    switch (setting) {
    case rate: return random.rate_hz;
    case glide: return random.glide;
    case step_size: return random.step_size;
    case level: return modulator.level;
    case bias: break;
    }
    return modulator.bias;
}

// How many of its control's units are 1 of a follower's setting: percent for
// Level and Bias, the engine's own for the rest.
double follower_units_of(std::size_t setting) noexcept
{
    return setting == engine::ModulatorSetting::level || setting == engine::ModulatorSetting::bias
               ? 100.0
               : 1.0;
}

// A follower's setting as the engine describes it.
const engine::EffectSetting& follower_setting_of(std::size_t setting)
{
    return engine::modulator_settings(engine::Follower{})[setting];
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
        if (!layer.devices.empty() && engine::id_of(layer.devices.front()) == device) {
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
    const auto* const modulator = std::get_if<engine::ModulatorId>(&source);
    return modulator != nullptr && project.per_voice(*modulator)
               ? project.modulator_owner(*modulator).track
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
    const auto id = std::get<engine::ModulatorId>(source);
    const engine::Modulator* const modulator = project.find_modulator(id);
    if (modulator == nullptr) {
        return {};
    }
    const engine::ModulatorOwner owner = project.modulator_owner(id);
    if (!owner.track) {
        return modulator->name;
    }
    const engine::Track& track =
        *owner.track == engine::main_track ? project.main() : project.track(*owner.track);
    const std::string on = *owner.track == engine::main_track ? "Main" : track.name;
    const auto* const stack =
        owner.stack ? track.device<engine::StackDevice>(*owner.stack) : nullptr;
    return on + ": " + (stack != nullptr ? stack->name + ": " : "") + modulator->name;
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

// A Layer's strip (STK-10): "Bass: Layer 1 Volume"; "?" for what is gone.
template <>
struct Shown<engine::LayerSettingDestination> {
    static std::string name(const Seen& seen, const engine::LayerSettingDestination& setting)
    {
        const engine::Layer* const layer = seen.project.layer(setting.layer);
        const engine::Track* const track = seen.project.track_with(setting.layer);
        static constexpr std::array<const char*, 3> words{"Volume", "Pan", "Mute"};
        return (track != nullptr ? track->name : std::string("?")) + ": "
               + (layer != nullptr ? layer->name : std::string("?")) + " "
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

double control_from_setting(const engine::Project& project,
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
        return control_from_setting(project, destination, value);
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
    return control_from_setting(session_.project(), destination, own);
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
    return mapping() ? voices_text(session_.project(), engine_, mapping_->source, destination)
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
    const auto add = [&](const auto& modulators) {
        for (const auto& modulator : modulators) {
            SourceItem shown = item(modulator.id, modulator.name);
            shown.on = modulator.modulator.on;
            shown.colour = modulator.modulator.colour;
            shown.output = modulator.output;
            shown.target = modulator.target;
            (modulator.target == view.project ? whole : track).items.push_back(std::move(shown));
        }
    };
    add(view.lfos);
    add(view.envelopes);
    add(view.sequencers);
    add(view.followers);
    add(view.randoms);
    add(view.clip_modulations);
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
    if (const auto* const modulator = std::get_if<engine::ModulatorId>(&source)) {
        return project.modulator_owner(*modulator).track;
    }
    if (const auto* const note = std::get_if<engine::NoteValueSource>(&source)) {
        return note->track;
    }
    const auto* const voice = std::get_if<engine::VoiceSource>(&source);
    const engine::Track* const track = voice != nullptr
                                           ? project.track_with(voice->device)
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
            if (const engine::Follower* const follower = modulator.follower()) {
                FollowerView shown{.id = modulator.id,
                                   .target = target,
                                   .name = prefix + modulator.name,
                                   .modulator = modulator,
                                   .output = engine_.modulator_output(modulator.id)};
                for (std::size_t n = 0; n < follower_controls.size(); ++n) {
                    shown.modulation[n] = control_modulation(
                        project, engine_,
                        engine::ModulatorSettingDestination{modulator.id, follower_controls[n]});
                }
                if (!follower->source) {
                    shown.source_name = target.track ? "Own track" : "Main";
                } else if (*follower->source == engine::main_track) {
                    shown.source_name = "Main";
                } else if (const auto track = std::ranges::find(project.tracks(), *follower->source,
                                                                &engine::Track::id);
                           track != project.tracks().end()) {
                    shown.source_name = track->name;
                }
                view.followers.push_back(std::move(shown));
                list(modulator.id, view.followers.back().name);
                continue;
            }
            if (modulator.of_clips()) {
                ClipModulationView shown{.id = modulator.id,
                                         .target = target,
                                         .name = prefix + modulator.name,
                                         .modulator = modulator,
                                         .output = engine_.modulator_output(modulator.id)};
                for (std::size_t n = 0; n < clip_modulation_controls.size(); ++n) {
                    shown.modulation[n] = control_modulation(
                        project, engine_,
                        engine::ModulatorSettingDestination{modulator.id,
                                                            clip_modulation_controls[n]});
                }
                view.clip_modulations.push_back(std::move(shown));
                list(modulator.id, view.clip_modulations.back().name);
                continue;
            }
            if (modulator.step_sequencer() != nullptr) {
                SequencerView shown{.id = modulator.id,
                                    .target = target,
                                    .name = prefix + modulator.name,
                                    .modulator = modulator,
                                    .output = engine_.modulator_output(modulator.id),
                                    .triggers = triggers_of(target)};
                for (std::size_t n = 0; n < sequencer_settings.size(); ++n) {
                    shown.modulation[n] = control_modulation(
                        project, engine_,
                        engine::ModulatorSettingDestination{
                            modulator.id, setting_index(sequencer_settings[n])});
                }
                const auto named = std::ranges::find(shown.triggers, modulator.trigger,
                                                     &TriggerView::trigger);
                shown.trigger_name = named != shown.triggers.end() ? named->name : "";
                view.sequencers.push_back(std::move(shown));
                list(modulator.id, view.sequencers.back().name);
                continue;
            }
            if (modulator.random() != nullptr) {
                RandomView shown{.id = modulator.id,
                                 .target = target,
                                 .name = prefix + modulator.name,
                                 .modulator = modulator,
                                 .output = engine_.modulator_output(modulator.id),
                                 .triggers = triggers_of(target)};
                for (std::size_t n = 0; n < random_settings.size(); ++n) {
                    shown.modulation[n] = control_modulation(
                        project, engine_,
                        engine::ModulatorSettingDestination{modulator.id,
                                                            setting_index(random_settings[n])});
                }
                const auto named = std::ranges::find(shown.triggers, modulator.trigger,
                                                     &TriggerView::trigger);
                shown.trigger_name = named != shown.triggers.end() ? named->name : "";
                view.randoms.push_back(std::move(shown));
                list(modulator.id, view.randoms.back().name);
                continue;
            }
            if (modulator.envelope() != nullptr) {
                EnvelopeView shown{.id = modulator.id,
                                   .target = target,
                                   .name = prefix + modulator.name,
                                   .modulator = modulator,
                                   .output = engine_.modulator_output(modulator.id),
                                   .triggers = triggers_of(target)};
                for (std::size_t n = 0; n < envelope_settings.size(); ++n) {
                    shown.modulation[n] = control_modulation(
                        project, engine_,
                        engine::ModulatorSettingDestination{
                            modulator.id, setting_index(envelope_settings[n])});
                }
                const auto named = std::ranges::find(shown.triggers, modulator.trigger,
                                                     &TriggerView::trigger);
                shown.trigger_name = named != shown.triggers.end() ? named->name : "";
                view.envelopes.push_back(std::move(shown));
                list(modulator.id, view.envelopes.back().name);
                continue;
            }
            if (modulator.lfo() == nullptr) {
                continue;
            }
            LfoView shown{.id = modulator.id,
                          .target = target,
                          .name = prefix + modulator.name,
                          .modulator = modulator,
                          .output = engine_.modulator_output(modulator.id)};
            for (std::size_t n = 0; n < lfo_settings.size(); ++n) {
                shown.modulation[n] = control_modulation(
                    project, engine_,
                    engine::ModulatorSettingDestination{modulator.id,
                                                        setting_index(lfo_settings[n])});
            }
            view.lfos.push_back(std::move(shown));
            list(modulator.id, view.lfos.back().name);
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
        for (const engine::NoteValue value : {velocity, pitch, random}) {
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
    if (mapping()) {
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
    if (const auto* const modulator = std::get_if<engine::ModulatorId>(&*view.selected)) {
        view.can_be_per_voice = project.can_be_per_voice(*modulator);
        view.per_voice = project.per_voice(*modulator);
    }
    for (const engine::ModulationAmount& amount : project.amounts()) {
        if (amount.source != *view.selected) {
            continue;
        }
        AmountView shown{.id = amount.id,
                         .destination = destination_name(amount.destination),
                         .curve = amount.curve,
                         .unipolar = amount.unipolar,
                         .source_unipolar = engine::is_unipolar(amount.source),
                         .mode = amount.mode};
        shown.lateness = lateness_text(engine_.amount_lateness(amount.id), engine_.device_rate());
        shown.voices = voices_text(project, engine_, amount.source, amount.destination);
        if (amount.mode == engine::ModulationMode::offset) {
            shown.strength = amount.strength;
            shown.modulation =
                control_modulation(project, engine_, engine::AmountDestination{amount.id});
        } else {
            shown.minimum = control_from_setting(project, amount.destination, amount.minimum);
            shown.maximum = control_from_setting(project, amount.destination, amount.maximum);
            const auto reach = reach_of(amount.destination);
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

// ---- LFOs ---------------------------------------------------------------------

engine::ModulatorId ModulationModel::with_default(engine::ModulatorId added)
{
    engine::Project& project = session_.project();
    if (const auto preset = default_preset_
                                ? default_preset_(engine::preset_kind(project.modulator(added)))
                                : std::nullopt) {
        project.replace_settings(added, preset->content,
                                 std::get<engine::ModulatorId>(preset->what));
    }
    return added;
}

std::string ModulationModel::add_lfo(const Target& target)
{
    if (find(target) == nullptr) {
        return track_gone;
    }
    return edit("Add LFO", [&]() -> std::string {
        engine::Project& project = session_.project();
        select(with_default(project.add_lfo(target.owner())));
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
    }
}
} // namespace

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
    const engine::ModulatorOwner owner = project.modulator_owner(id);
    const Target target{.project = session_.generation(), .track = owner.track, .stack = owner.stack};
    return change_modulator(
        target, id, played("Change " + kind_name(id) + " " + std::string(settings[setting].name)),
        gesture,
        [&](engine::Modulator& modulator) -> std::string {
            if (setting == engine::ModulatorSetting::level) {
                modulator.level = value;
            } else if (setting == engine::ModulatorSetting::bias) {
                modulator.bias = value;
            } else if (engine::Lfo* const lfo = modulator.lfo()) {
                engine::set_lfo_setting(*lfo, setting, value);
            } else if (engine::Envelope* const envelope = modulator.envelope()) {
                engine::set_envelope_setting(*envelope, setting, value);
            } else if (engine::StepSequencer* const sequencer = modulator.step_sequencer()) {
                engine::set_step_sequencer_setting(*sequencer, setting, value);
            } else if (engine::Follower* const follower = modulator.follower()) {
                engine::set_follower_setting(*follower, setting, value);
            } else if (engine::RandomModulator* const random = modulator.random()) {
                engine::set_random_setting(*random, setting, value);
            }
            go_by(modulator, setting);
            return {};
        },
        setting);
}

std::string ModulationModel::kind_name(engine::ModulatorId id) const
{
    const engine::Modulator* const modulator = session_.project().find_modulator(id);
    return modulator != nullptr ? engine::modulator_kind_name(modulator->kind) : "LFO";
}

template <class Change>
std::string ModulationModel::change_envelope(const Target& target, engine::ModulatorId id,
                                             EditName name, Gesture gesture, Change&& change)
{
    return change_modulator(target, id, std::move(name), gesture,
                            [&](engine::Modulator& modulator) -> std::string {
                                engine::Envelope* const envelope = modulator.envelope();
                                return envelope != nullptr
                                           ? std::forward<Change>(change)(*envelope)
                                           : std::string(not_envelope);
                            });
}

template <class Change>
std::string ModulationModel::change_lfo(const Target& target, engine::ModulatorId id,
                                        EditName name, Gesture gesture, Change&& change)
{
    return change_modulator(target, id, std::move(name), gesture,
                            [&](engine::Modulator& modulator) -> std::string {
                                engine::Lfo* const lfo = modulator.lfo();
                                return lfo != nullptr ? std::forward<Change>(change)(*lfo)
                                                      : std::string(not_lfo);
                            });
}

std::string ModulationModel::set_lfo_rate(const Target& target, engine::ModulatorId id,
                                          double rate_hz, Gesture gesture)
{
    return change_lfo(target, id, played("Change LFO Rate"), gesture, [&](engine::Lfo& lfo) -> std::string {
        if (std::isnan(rate_hz)) {
            return "That is not a rate.";
        }
        const ControlSpec control = rate_control(lfo.on_times_ten());
        lfo.rate_hz = std::clamp(rate_hz, control.min, control.max);
        lfo.synced = false;
        return {};
    });
}

std::string ModulationModel::set_lfo_times_ten(const Target& target, engine::ModulatorId id,
                                               bool times_ten)
{
    return change_lfo(target, id, played("Change LFO Rate Range"), {}, [&](engine::Lfo& lfo) -> std::string {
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

std::string ModulationModel::set_lfo_synced(const Target& target, engine::ModulatorId id,
                                            bool synced)
{
    return change_lfo(target, id, played(synced ? "Sync LFO" : "Unsync LFO"), {},
                      [&](engine::Lfo& lfo) -> std::string {
                          lfo.synced = synced;
                          return {};
                      });
}

std::string ModulationModel::set_lfo_cycle(const Target& target, engine::ModulatorId id,
                                           engine::LfoCycle cycle)
{
    return change_lfo(target, id, played("Change LFO Rate"), {}, [&](engine::Lfo& lfo) -> std::string {
        lfo.synced = true;
        lfo.cycle = cycle;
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
        return not_lfo;
    }
    if (lfo->synced) {
        return "A synced LFO follows the transport.";
    }
    return engine_.retrigger_lfo(id) ? std::string{} : could_not;
}

std::string ModulationModel::set_lfo_waveform(const Target& target, engine::ModulatorId id,
                                              engine::LfoWaveform waveform)
{
    return change_lfo(target, id, played("Change LFO Waveform"), {}, [&](engine::Lfo& lfo) -> std::string {
        lfo.waveform = waveform;
        return {};
    });
}

std::string ModulationModel::set_lfo(const Target& target, engine::ModulatorId id,
                                     LfoSetting setting, double value, Gesture gesture)
{
    return change_modulator(target, id, played("Change LFO " + lfo_setting_name(setting)), gesture,
                      [&](engine::Modulator& modulator) -> std::string {
                          if (modulator.lfo() == nullptr) {
                              return not_lfo;
                          }
                          engine::Lfo& lfo = *modulator.lfo();
                          if (!takes(lfo, setting)) {
                              return "That waveform does not take " + lfo_setting_name(setting) + ".";
                          }
                          if (std::isnan(value)) {
                              return could_not;
                          }
                          const ControlSpec control = lfo_control(setting);
                          const double clamped = std::clamp(value, control.min, control.max);
                          if (setting == LfoSetting::steps) {
                              const int steps = static_cast<int>(std::lround(clamped));
                              lfo.steps = steps < engine::Lfo::min_steps ? 0 : steps;
                          } else {
                              field_of(modulator, setting) = clamped / units_of(setting);
                          }
                          return {};
                      },
                      setting_index(setting));
}

std::string ModulationModel::set_lfo_hold(const Target& target, engine::ModulatorId id, bool hold)
{
    return change_lfo(target, id, played(hold ? "Hold LFO" : "Release LFO"), {},
                      [&](engine::Lfo& lfo) -> std::string {
                          lfo.hold = hold;
                          return {};
                      });
}

// ---- Envelopes ------------------------------------------------------------------

std::string ModulationModel::add_envelope(const Target& target)
{
    if (find(target) == nullptr) {
        return track_gone;
    }
    return edit("Add Envelope", [&]() -> std::string {
        engine::Project& project = session_.project();
        select(with_default(project.add_envelope(target.owner())));
        return {};
    });
}

std::string ModulationModel::set_envelope(const Target& target, engine::ModulatorId id,
                                          EnvelopeSetting setting, double value, Gesture gesture)
{
    return change_modulator(target, id, played("Change Envelope " + envelope_setting_name(setting)),
                            gesture, [&](engine::Modulator& modulator) -> std::string {
                                if (modulator.envelope() == nullptr) {
                                    return not_envelope;
                                }
                                if (std::isnan(value)) {
                                    return could_not;
                                }
                                const ControlSpec control = envelope_control(setting);
                                envelope_field_of(modulator, setting) =
                                    std::clamp(value, control.min, control.max)
                                    / envelope_units_of(setting);
                                return {};
                            },
                            setting_index(setting));
}

std::string ModulationModel::set_envelope_mode(const Target& target, engine::ModulatorId id,
                                               engine::EnvelopeMode mode)
{
    return change_envelope(target, id, played("Change Envelope Mode"), {},
                           [&](engine::Envelope& envelope) -> std::string {
                               envelope.mode = mode;
                               return {};
                           });
}

std::string ModulationModel::set_envelope_from_zero(const Target& target, engine::ModulatorId id,
                                                    bool from_zero)
{
    return change_envelope(target, id, played("Change Envelope From Zero"), {},
                           [&](engine::Envelope& envelope) -> std::string {
                               envelope.from_zero = from_zero;
                               return {};
                           });
}

std::string ModulationModel::set_envelope_legato(const Target& target, engine::ModulatorId id,
                                                 bool legato)
{
    return change_envelope(target, id, played("Change Envelope Legato"), {},
                           [&](engine::Envelope& envelope) -> std::string {
                               envelope.legato = legato;
                               return {};
                           });
}

// ---- Step sequencers -------------------------------------------------------------

template <class Change>
std::string ModulationModel::change_sequencer(const Target& target, engine::ModulatorId id,
                                              EditName name, Gesture gesture, Change&& change)
{
    return change_modulator(target, id, std::move(name), gesture,
                            [&](engine::Modulator& modulator) -> std::string {
                                engine::StepSequencer* const sequencer =
                                    modulator.step_sequencer();
                                return sequencer != nullptr
                                           ? std::forward<Change>(change)(*sequencer)
                                           : std::string(not_sequencer);
                            });
}

std::string ModulationModel::add_step_sequencer(const Target& target)
{
    if (find(target) == nullptr) {
        return track_gone;
    }
    return edit("Add Sequencer", [&]() -> std::string {
        engine::Project& project = session_.project();
        select(with_default(project.add_step_sequencer(target.owner())));
        return {};
    });
}

std::string ModulationModel::set_sequencer(const Target& target, engine::ModulatorId id,
                                           SequencerSetting setting, double value,
                                           Gesture gesture)
{
    return change_modulator(target, id, played("Change Sequencer " + sequencer_setting_name(setting)),
                            gesture, [&](engine::Modulator& modulator) -> std::string {
                                if (modulator.step_sequencer() == nullptr) {
                                    return not_sequencer;
                                }
                                if (std::isnan(value)) {
                                    return could_not;
                                }
                                const ControlSpec control = sequencer_control(setting);
                                sequencer_field_of(modulator, setting) =
                                    std::clamp(value, control.min, control.max)
                                    / sequencer_units_of(setting);
                                if (setting == SequencerSetting::rate) {
                                    modulator.step_sequencer()->synced = false;
                                }
                                return {};
                            },
                            setting_index(setting));
}

std::string ModulationModel::set_sequencer_synced(const Target& target, engine::ModulatorId id,
                                                  bool synced)
{
    return change_sequencer(target, id, played(synced ? "Sync Sequencer" : "Unsync Sequencer"), {},
                            [&](engine::StepSequencer& sequencer) -> std::string {
                                sequencer.synced = synced;
                                return {};
                            });
}

std::string ModulationModel::set_sequencer_length(const Target& target, engine::ModulatorId id,
                                                  engine::LfoCycle length)
{
    return change_sequencer(target, id, played("Change Sequencer Rate"), {},
                            [&](engine::StepSequencer& sequencer) -> std::string {
                                sequencer.synced = true;
                                sequencer.length = length;
                                return {};
                            });
}

std::string ModulationModel::set_sequencer_direction(const Target& target, engine::ModulatorId id,
                                                     engine::StepDirection direction)
{
    return change_sequencer(target, id, played("Change Sequencer Direction"), {},
                            [&](engine::StepSequencer& sequencer) -> std::string {
                                sequencer.direction = direction;
                                return {};
                            });
}

std::string ModulationModel::set_step_count(const Target& target, engine::ModulatorId id,
                                            int count)
{
    return change_sequencer(target, id, played("Change Sequencer Steps"), {},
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
    return change_sequencer(target, id, played("Change Sequencer Step"), gesture,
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
    return change_sequencer(target, id, played(by < 0 ? "Shift Steps Left" : "Shift Steps Right"), {},
                            [&](engine::StepSequencer& sequencer) -> std::string {
                                const int count = sequencer.count;
                                const int places = ((by % count) + count) % count;
                                const auto first = sequencer.steps.begin();
                                std::rotate(first, first + (count - places), first + count);
                                return {};
                            });
}

std::string ModulationModel::click_sequencer_setting(engine::ModulatorId sequencer,
                                                     SequencerSetting setting)
{
    return click(engine::ModulatorSettingDestination{sequencer, setting_index(setting)});
}

std::size_t ModulationModel::setting_index(SequencerSetting setting) noexcept
{
    using enum SequencerSetting;
    switch (setting) {
    case rate: return engine::StepSequencerSetting::rate;
    case glide: return engine::StepSequencerSetting::glide;
    case randomness: return engine::StepSequencerSetting::randomness;
    case level: return engine::ModulatorSetting::level;
    case bias: break;
    }
    return engine::ModulatorSetting::bias;
}

double ModulationModel::sequencer_control_from_setting(SequencerSetting setting,
                                                       double value) noexcept
{
    return value * sequencer_units_of(setting);
}

std::string ModulationModel::sequencer_setting_name(SequencerSetting setting)
{
    using enum SequencerSetting;
    switch (setting) {
    case rate: return "Rate";
    case glide: return "Glide";
    case randomness: return "Randomness";
    case level: return "Level";
    case bias: break;
    }
    return "Bias";
}

ControlSpec ModulationModel::sequencer_control(SequencerSetting setting)
{
    const double first = sequencer_control_value(
        engine::Modulator{.kind = engine::StepSequencer{}}, setting);
    if (setting == SequencerSetting::rate) {
        return {.min = engine::StepSequencer::min_rate_hz,
                .max = engine::StepSequencer::max_rate_hz,
                .default_value = first,
                .unit = "Hz",
                .decimals = 2,
                .curve = ControlSpec::Curve::logarithmic};
    }
    return {.min = setting == SequencerSetting::bias ? -100.0 : 0.0,
            .max = 100.0,
            .default_value = first,
            .unit = "%",
            .decimals = 0};
}

double ModulationModel::sequencer_control_value(const engine::Modulator& sequencer,
                                                SequencerSetting setting)
{
    return sequencer_field_of(sequencer, setting) * sequencer_units_of(setting);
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

// ---- Random Modulators -----------------------------------------------------------

template <class Change>
std::string ModulationModel::change_random(const Target& target, engine::ModulatorId id,
                                           EditName name, Gesture gesture, Change&& change)
{
    return change_modulator(target, id, std::move(name), gesture,
                            [&](engine::Modulator& modulator) -> std::string {
                                engine::RandomModulator* const random = modulator.random();
                                return random != nullptr ? std::forward<Change>(change)(*random)
                                                         : std::string(not_random);
                            });
}

std::string ModulationModel::add_random(const Target& target)
{
    if (find(target) == nullptr) {
        return track_gone;
    }
    return edit("Add Random", [&]() -> std::string {
        engine::Project& project = session_.project();
        select(with_default(project.add_random(target.owner())));
        return {};
    });
}

std::string ModulationModel::set_random(const Target& target, engine::ModulatorId id,
                                        RandomSetting setting, double value, Gesture gesture)
{
    return change_modulator(target, id, played("Change Random " + random_setting_name(setting)), gesture,
                            [&](engine::Modulator& modulator) -> std::string {
                                if (modulator.random() == nullptr) {
                                    return not_random;
                                }
                                if (std::isnan(value)) {
                                    return could_not;
                                }
                                const ControlSpec control = random_control(setting);
                                random_field_of(modulator, setting) =
                                    std::clamp(value, control.min, control.max)
                                    / random_units_of(setting);
                                if (setting == RandomSetting::rate) {
                                    modulator.random()->synced = false;
                                }
                                return {};
                            },
                            setting_index(setting));
}

std::string ModulationModel::set_random_synced(const Target& target, engine::ModulatorId id,
                                               bool synced)
{
    return change_random(target, id, played(synced ? "Sync Random" : "Unsync Random"), {},
                         [&](engine::RandomModulator& random) -> std::string {
                             random.synced = synced;
                             return {};
                         });
}

std::string ModulationModel::set_random_length(const Target& target, engine::ModulatorId id,
                                               engine::LfoCycle length)
{
    return change_random(target, id, played("Change Random Rate"), {},
                         [&](engine::RandomModulator& random) -> std::string {
                             random.synced = true;
                             random.length = length;
                             return {};
                         });
}

std::string ModulationModel::set_random_character(const Target& target, engine::ModulatorId id,
                                                  engine::RandomCharacter character)
{
    return change_random(target, id, played("Change Random Character"), {},
                         [&](engine::RandomModulator& random) -> std::string {
                             random.character = character;
                             return {};
                         });
}

std::string ModulationModel::reseed(const Target& target, engine::ModulatorId id)
{
    return change_random(target, id, played("Reseed Random"), {},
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

std::string ModulationModel::click_random_setting(engine::ModulatorId random,
                                                  RandomSetting setting)
{
    return click(engine::ModulatorSettingDestination{random, setting_index(setting)});
}

std::size_t ModulationModel::setting_index(RandomSetting setting) noexcept
{
    using enum RandomSetting;
    switch (setting) {
    case rate: return engine::RandomSetting::rate;
    case glide: return engine::RandomSetting::glide;
    case step_size: return engine::RandomSetting::step_size;
    case level: return engine::ModulatorSetting::level;
    case bias: break;
    }
    return engine::ModulatorSetting::bias;
}

bool ModulationModel::uses(engine::RandomCharacter character, RandomSetting setting) noexcept
{
    return (setting != RandomSetting::glide || character == engine::RandomCharacter::hold)
           && (setting != RandomSetting::step_size
               || character == engine::RandomCharacter::wander);
}

std::string ModulationModel::character_name(engine::RandomCharacter character)
{
    switch (character) {
    case engine::RandomCharacter::drift: return "Drift";
    case engine::RandomCharacter::wander: return "Wander";
    case engine::RandomCharacter::turbulence: return "Turbulence";
    case engine::RandomCharacter::hold: break;
    }
    return "Hold";
}

std::string ModulationModel::random_setting_name(RandomSetting setting)
{
    using enum RandomSetting;
    switch (setting) {
    case rate: return "Rate";
    case glide: return "Glide";
    case step_size: return "Step Size";
    case level: return "Level";
    case bias: break;
    }
    return "Bias";
}

ControlSpec ModulationModel::random_control(RandomSetting setting)
{
    const double first =
        random_control_value(engine::Modulator{.kind = engine::RandomModulator{}}, setting);
    if (setting == RandomSetting::rate) {
        return {.min = engine::RandomModulator::min_rate_hz,
                .max = engine::RandomModulator::max_rate_hz,
                .default_value = first,
                .unit = "Hz",
                .decimals = 2,
                .curve = ControlSpec::Curve::logarithmic};
    }
    const double least = setting == RandomSetting::bias ? -100.0
                         : setting == RandomSetting::step_size
                             ? 100.0 * engine::RandomModulator::min_step_size
                             : 0.0;
    return {.min = least, .max = 100.0, .default_value = first, .unit = "%", .decimals = 0};
}

double ModulationModel::random_control_value(const engine::Modulator& random,
                                             RandomSetting setting)
{
    return random_field_of(random, setting) * random_units_of(setting);
}

double ModulationModel::random_control_from_setting(RandomSetting setting, double value) noexcept
{
    return value * random_units_of(setting);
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

std::string ModulationModel::add_clip_modulation(const Target& target)
{
    if (find(target) == nullptr) {
        return track_gone;
    }
    if (!takes_clip_modulation(target)) {
        return only_with_clips;
    }
    if (!can_add_clip_modulation(target)) {
        return enough_clip_modulation;
    }
    return edit("Add Clip Modulation", [&]() -> std::string {
        engine::Project& project = session_.project();
        select(with_default(project.add_clip_modulation(*target.track)));
        return {};
    });
}

std::string ModulationModel::click_clip_modulation_setting(engine::ModulatorId modulator,
                                                           std::size_t setting)
{
    return click(engine::ModulatorSettingDestination{modulator, setting});
}

// ---- Followers -------------------------------------------------------------------

std::string ModulationModel::add_follower(const Target& target)
{
    if (find(target) == nullptr) {
        return track_gone;
    }
    return edit("Add Follower", [&]() -> std::string {
        engine::Project& project = session_.project();
        select(with_default(project.add_follower(target.owner())));
        return {};
    });
}

std::string ModulationModel::set_follower(const Target& target, engine::ModulatorId id,
                                          std::size_t setting, double value, Gesture gesture)
{
    if (setting >= engine::FollowerSetting::count) {
        return "A follower has no such setting.";
    }
    return change_modulator(
        target, id, played("Change Follower " + follower_setting_name(setting)), gesture,
        [&](engine::Modulator& modulator) -> std::string {
            engine::Follower* const follower = modulator.follower();
            if (follower == nullptr) {
                return not_follower;
            }
            if (std::isnan(value)) {
                return could_not;
            }
            const ControlSpec control = follower_control(setting);
            const double held = std::clamp(value, control.min, control.max);
            if (setting == engine::ModulatorSetting::level) {
                modulator.level = held / follower_units_of(setting);
            } else if (setting == engine::ModulatorSetting::bias) {
                modulator.bias = held / follower_units_of(setting);
            } else {
                engine::set_follower_setting(*follower, setting, held);
            }
            if (setting == engine::FollowerSetting::delay) {
                follower->delay_synced = false;
            } else if (setting == engine::FollowerSetting::delay_note) {
                follower->delay_synced = true;
            }
            return {};
        },
        setting);
}

std::string ModulationModel::set_follower_source(const Target& target, engine::ModulatorId id,
                                                 std::optional<engine::TrackId> source)
{
    if (source && *source != engine::main_track
        && std::ranges::find(session_.project().tracks(), *source, &engine::Track::id)
               == session_.project().tracks().end()) {
        return track_gone;
    }
    return change_modulator(target, id, played("Change Follower Source"), {},
                            [&](engine::Modulator& modulator) -> std::string {
                                engine::Follower* const follower = modulator.follower();
                                if (follower == nullptr) {
                                    return not_follower;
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
                                    return not_follower;
                                }
                                follower->tap = tap;
                                return {};
                            });
}

std::vector<TrackChoice> ModulationModel::follower_sources() const
{
    std::vector<TrackChoice> choices{{.id = engine::main_track, .name = "Main", .loop = {}}};
    for (const engine::Track& track : session_.project().tracks()) {
        choices.push_back({.id = track.id, .name = track.name, .loop = {}});
    }
    return choices;
}

std::string ModulationModel::click_follower_setting(engine::ModulatorId follower,
                                                    std::size_t setting)
{
    return click(engine::ModulatorSettingDestination{follower, setting});
}

std::string ModulationModel::follower_setting_name(std::size_t setting)
{
    return std::string(follower_setting_of(setting).name);
}

ControlSpec ModulationModel::follower_control(std::size_t setting)
{
    const engine::EffectSetting& described = follower_setting_of(setting);
    const double units = follower_units_of(setting);
    ControlSpec control = ChainModel::effect_setting_control(described);
    control.min = described.min * units;
    control.max = described.max * units;
    control.default_value = described.initial * units;
    if (units != 1.0) {
        control.unit = "%";
        control.decimals = 0;
    }
    return control;
}

double ModulationModel::follower_control_value(const engine::Modulator& follower,
                                               std::size_t setting)
{
    return engine::modulator_setting(follower, setting) * follower_units_of(setting);
}

double ModulationModel::follower_control_from_setting(std::size_t setting, double value) noexcept
{
    return value * follower_units_of(setting);
}

std::vector<std::string> ModulationModel::follower_choices(std::size_t setting)
{
    std::vector<std::string> names;
    for (const engine::EffectSettingChoice& choice : follower_setting_of(setting).choices) {
        names.emplace_back(choice.name);
    }
    return names;
}

// ---- Modulators -----------------------------------------------------------------

std::vector<ModulationModel::TriggerView> ModulationModel::triggers_of(const Target& target) const
{
    using enum engine::TriggerKind;
    std::vector<TriggerView> triggers;
    const engine::Project& project = session_.project();
    const engine::Track* const own =
        target.track ? track_of(project, *target.track) : nullptr;
    if (own != nullptr && own->kind == engine::TrackKind::midi) {
        triggers.push_back({{.kind = notes}, "Notes"});
    }
    if (own != nullptr) {
        triggers.push_back({{.kind = launches}, "Launches"});
    }
    for (const engine::Track& track : project.tracks()) {
        if (&track == own) {
            continue;
        }
        if (track.kind == engine::TrackKind::midi) {
            triggers.push_back({{.kind = notes, .track = track.id}, "Notes of " + track.name});
        }
        triggers.push_back({{.kind = launches, .track = track.id}, "Launches on " + track.name});
    }
    triggers.push_back({{.kind = transport}, "Transport"});
    triggers.push_back({{.kind = hand}, "By hand"});
    return triggers;
}

std::string ModulationModel::set_trigger(const Target& target, engine::ModulatorId id,
                                         const engine::ModulatorTrigger& trigger)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    const auto choices = triggers_of(target);
    if (std::ranges::find(choices, trigger, &TriggerView::trigger) == choices.end()) {
        const bool there = !trigger.track || track_of(session_.project(), *trigger.track) != nullptr;
        return !there ? std::string(track_gone)
               : trigger.kind == engine::TriggerKind::notes
                   ? std::string("Only a MIDI Track has notes to start it.")
                   : std::string(could_not);
    }
    return change_modulator(target, id, played("Change " + kind_name(id) + " Trigger"), {},
                            [&](engine::Modulator& modulator) -> std::string {
                                modulator.trigger = trigger;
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

std::string ModulationModel::set_per_voice(const Target& target, engine::ModulatorId id,
                                           bool per_voice)
{
    return change_modulator(target, id, played("Change " + kind_name(id) + " Per Voice"), {},
                            [&](engine::Modulator& modulator) -> std::string {
                                if (!session_.project().can_be_per_voice(id)) {
                                    return "Only on a MIDI Track is there a voice for each note.";
                                }
                                modulator.per_voice = per_voice;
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

std::string ModulationModel::click_lfo_setting(engine::ModulatorId lfo, LfoSetting setting)
{
    return click(engine::ModulatorSettingDestination{lfo, setting_index(setting)});
}

std::string ModulationModel::click_envelope_setting(engine::ModulatorId envelope,
                                                    EnvelopeSetting setting)
{
    return click(engine::ModulatorSettingDestination{envelope, setting_index(setting)});
}

std::size_t ModulationModel::setting_index(EnvelopeSetting setting) noexcept
{
    using enum EnvelopeSetting;
    switch (setting) {
    case delay: return engine::EnvelopeSetting::delay;
    case attack: return engine::EnvelopeSetting::attack;
    case hold: return engine::EnvelopeSetting::hold;
    case decay: return engine::EnvelopeSetting::decay;
    case sustain: return engine::EnvelopeSetting::sustain;
    case release: return engine::EnvelopeSetting::release;
    case attack_curve: return engine::EnvelopeSetting::attack_curve;
    case decay_curve: return engine::EnvelopeSetting::decay_curve;
    case release_curve: return engine::EnvelopeSetting::release_curve;
    case velocity: return engine::EnvelopeSetting::velocity;
    case level: return engine::ModulatorSetting::level;
    case bias: break;
    }
    return engine::ModulatorSetting::bias;
}

double ModulationModel::envelope_control_from_setting(EnvelopeSetting setting,
                                                      double value) noexcept
{
    return value * envelope_units_of(setting);
}

std::size_t ModulationModel::setting_index(LfoSetting setting) noexcept
{
    using enum LfoSetting;
    switch (setting) {
    case shape: return engine::LfoSetting::shape;
    case steps: return engine::LfoSetting::steps;
    case jitter: return engine::LfoSetting::jitter;
    case smooth: return engine::LfoSetting::smooth;
    case level: return engine::ModulatorSetting::level;
    case bias: return engine::ModulatorSetting::bias;
    case phase: break;
    }
    return engine::LfoSetting::phase;
}

double ModulationModel::lfo_control_from_setting(LfoSetting setting, double value) noexcept
{
    if (setting != LfoSetting::steps) {
        return value * units_of(setting);
    }
    // The Destination counts Off, then the steps from the fewest.
    return value < 0.5 ? engine::Lfo::min_steps - 1.0 : value + engine::Lfo::min_steps - 1.0;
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

bool ModulationModel::mapping() const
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
    engine_.release(destination);
}

void ModulationModel::release_all()
{
    engine_.release_all();
}

bool ModulationModel::holds_any() const
{
    const engine::TransportState transport = engine_.transport().state();
    return !engine_.held_controls().empty() || transport.tempo_held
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
    if (const auto* const set = std::get_if<engine::ModulatorSettingDestination>(&destination);
        set != nullptr && source == engine::ModulationSource{set->modulator}) {
        const engine::Modulator* const own = project.find_modulator(set->modulator);
        const std::string kind = own == nullptr                       ? "A Modulator"
                                 : own->envelope() != nullptr         ? "An envelope"
                                 : own->step_sequencer() != nullptr   ? "A step sequencer"
                                 : own->follower() != nullptr         ? "A follower"
                                 : own->random() != nullptr           ? "A random Modulator"
                                 : own->of_clips()                    ? "Clip Modulation"
                                                                      : "An LFO";
        return kind + " cannot modulate its own settings.";
    }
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
    if (mapping()) {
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
        return "Pick a modulator to map first.";
    }
    const Picked picked = *mapping_;
    mapping_.reset();
    if (!has(picked)) {
        return std::holds_alternative<engine::ModulatorId>(picked.source) ? lfo_gone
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
    const double strength = reach && is_switch(reach->range)
                                ? engine::ModulationAmount::max_strength
                                : engine::ModulationAmount::default_strength;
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
    const bool one_way = amount->unipolar || engine::is_unipolar(amount->source);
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
        return "That mapping is a Range mapping: it goes from its minimum to its maximum.";
    }
    if (engine::is_unipolar(found->source)) {
        return "A voice's gate and velocity only ever go one way.";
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

std::string ModulationModel::lfo_setting_name(LfoSetting setting)
{
    switch (setting) {
    case LfoSetting::shape: return "Shape";
    case LfoSetting::steps: return "Steps";
    case LfoSetting::jitter: return "Jitter";
    case LfoSetting::smooth: return "Smooth";
    case LfoSetting::level: return "Level";
    case LfoSetting::bias: return "Bias";
    case LfoSetting::phase: break;
    }
    return "Phase";
}

ControlSpec ModulationModel::lfo_control(LfoSetting setting)
{
    const double first = lfo_control_value(engine::Modulator{.kind = engine::Lfo{}}, setting);
    if (setting == LfoSetting::steps) {
        // The value below the fewest steps there can be is off.
        return {.min = first,
                .max = engine::Lfo::max_steps,
                .default_value = first,
                .unit = {},
                .decimals = 0,
                .min_text = "Off"};
    }
    if (setting == LfoSetting::phase) {
        return {.min = 0.0, .max = 360.0, .default_value = first, .unit = "\u00b0", .decimals = 0};
    }
    const bool both_ways = setting == LfoSetting::shape || setting == LfoSetting::bias;
    return {.min = both_ways ? -100.0 : 0.0,
            .max = 100.0,
            .default_value = first,
            .unit = "%",
            .decimals = 0};
}

double ModulationModel::lfo_control_value(const engine::Modulator& lfo, LfoSetting setting)
{
    if (setting == LfoSetting::steps) {
        return std::max(lfo.lfo()->steps, engine::Lfo::min_steps - 1);
    }
    return field_of(lfo, setting) * units_of(setting);
}

bool ModulationModel::takes(const engine::Lfo& lfo, LfoSetting setting) noexcept
{
    return setting == LfoSetting::shape   ? engine::takes_shape(lfo.waveform)
           : setting == LfoSetting::steps ? engine::takes_steps(lfo.waveform)
                                          : true;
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

std::string ModulationModel::envelope_setting_name(EnvelopeSetting setting)
{
    using enum EnvelopeSetting;
    switch (setting) {
    case delay: return "Delay";
    case attack: return "Attack";
    case hold: return "Hold";
    case decay: return "Decay";
    case sustain: return "Sustain";
    case release: return "Release";
    case attack_curve: return "Attack Curve";
    case decay_curve: return "Decay Curve";
    case release_curve: return "Release Curve";
    case velocity: return "Velocity";
    case level: return "Level";
    case bias: break;
    }
    return "Bias";
}

ControlSpec ModulationModel::envelope_control(EnvelopeSetting setting)
{
    const double first =
        envelope_control_value(engine::Modulator{.kind = engine::Envelope{}}, setting);
    if (envelope_units_of(setting) == 1.0) {
        // A time: fine at the short end, where most are.
        return {.min = 0.0,
                .max = engine::Envelope::max_seconds,
                .default_value = first,
                .unit = "s",
                .decimals = 3,
                .curve = ControlSpec::Curve::cubic};
    }
    using enum EnvelopeSetting;
    const bool both_ways = setting == attack_curve || setting == decay_curve
                           || setting == release_curve || setting == bias;
    return {.min = both_ways ? -100.0 : 0.0,
            .max = 100.0,
            .default_value = first,
            .unit = "%",
            .decimals = 0};
}

double ModulationModel::envelope_control_value(const engine::Modulator& envelope,
                                               EnvelopeSetting setting)
{
    return envelope_field_of(envelope, setting) * envelope_units_of(setting);
}

std::string ModulationModel::mode_name(engine::EnvelopeMode mode)
{
    switch (mode) {
    case engine::EnvelopeMode::held: return "Held";
    case engine::EnvelopeMode::once: return "Once";
    case engine::EnvelopeMode::loop: break;
    }
    return "Loop";
}

} // namespace evenflow::app
