// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/modulation_model.hpp>

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/plugin_parameters.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

namespace evenflow::app {

namespace {

const char* const track_gone = "That track is no longer in the Project.";
const char* const device_gone = "That device is no longer in the Project.";
const char* const lfo_gone = "That LFO is no longer in the Project.";
const char* const voice_gone = "That voice is no longer in the Project.";
const char* const amount_gone = "That mapping is no longer in the Project.";
const char* const second_range = "That parameter has a Range mapping already.";
const char* const no_strength =
    "That mapping is a Range mapping: it has a range, not a strength.";
const char* const not_loaded = "The plugin is not loaded, so its range is not known.";
const char* const could_not = "That could not be done.";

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

// Where the LFO has a setting, any but Steps, and how many of its control's units
// are 1 there.
struct LfoField {
    double engine::Lfo::*value;
    double units = 100.0; // in percent
};

LfoField field_of(ModulationModel::LfoSetting setting) noexcept
{
    using enum ModulationModel::LfoSetting;
    switch (setting) {
    case jitter: return {&engine::Lfo::jitter};
    case smooth: return {&engine::Lfo::smooth};
    case level: return {&engine::Lfo::level};
    case bias: return {&engine::Lfo::bias};
    case phase: return {&engine::Lfo::phase_degrees, 1.0};
    case shape:
    case steps: break;
    }
    return {&engine::Lfo::shape};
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

std::string lfo_name(std::size_t place, bool projects)
{
    return (projects ? "Project LFO " : "LFO ") + std::to_string(place + 1);
}

// "Bass: Voice 1 pitch"; "?" if the device is gone.
std::string voice_name(const engine::Project& project, engine::DeviceId device, std::size_t voice,
                       engine::VoiceOutput output)
{
    for (const engine::Track& track : project.tracks()) {
        const engine::PitchGateDevice* const pitch_gate = track.pitch_gate();
        if (pitch_gate != nullptr && pitch_gate->id == device) {
            return track.name + ": " + voice_name(voice, output);
        }
    }
    return "?";
}

// The Source's name with its track's, as it is told apart from any other.
std::string full_name(const engine::Project& project, const engine::ModulationSource& source)
{
    if (const auto* voice = std::get_if<engine::VoiceSource>(&source)) {
        return voice_name(project, voice->device, voice->voice, voice->output);
    }
    const auto id = std::get<engine::ModulatorId>(source);
    const auto place = [id](const std::vector<engine::Lfo>& lfos) -> std::optional<std::size_t> {
        const auto found = std::ranges::find(lfos, id, &engine::Lfo::id);
        if (found == lfos.end()) {
            return std::nullopt;
        }
        return static_cast<std::size_t>(found - lfos.begin());
    };
    if (const auto n = place(project.modulators())) {
        return lfo_name(*n, true);
    }
    for (const engine::Track& track : project.tracks()) {
        if (const auto n = place(track.modulators)) {
            return track.name + ": " + lfo_name(*n, false);
        }
    }
    return {};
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

std::optional<ModulationModel::Reach> ModulationModel::reach_of(
    const engine::ModulationDestination& destination) const
{
    const engine::Project& project = session_.project();
    const auto reach = engine::destination_reach(
        project, {.plugins = &engine_.plugins(), .cv_span = cv_span_}, destination);
    if (!reach) {
        return std::nullopt;
    }
    return Reach{reach->range, control_of(Seen{project, engine_.plugins()}, *reach, destination),
                 reach->base_value};
}

const std::vector<engine::Lfo>* ModulationModel::find(const Target& target) const
{
    if (target.project != session_.generation()) {
        return nullptr;
    }
    if (!target.track) {
        return &session_.project().modulators();
    }
    const engine::Track* const track = track_of(session_.project(), *target.track);
    return track != nullptr ? &track->modulators : nullptr;
}

std::string ModulationModel::missing(const Target& target, engine::ModulatorId id) const
{
    const std::vector<engine::Lfo>* const lfos = find(target);
    if (lfos == nullptr) {
        return track_gone;
    }
    return std::ranges::count(*lfos, id, &engine::Lfo::id) == 0 ? lfo_gone : std::string();
}

bool ModulationModel::has(const Picked& picked) const
{
    return picked.project == session_.generation() && session_.project().has(picked.source);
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
    const auto add = [&](const Target& target, const std::vector<engine::Lfo>& lfos) {
        for (std::size_t n = 0; n < lfos.size(); ++n) {
            const engine::Lfo& lfo = lfos[n];
            view.lfos.push_back({.id = lfo.id,
                                 .target = target,
                                 .name = lfo_name(n, !target.track),
                                 .settings = lfo});
            list(lfo.id, view.lfos.back().name);
        }
    };
    view.project = {session_.generation(), std::nullopt};
    add(view.project, project.modulators());

    const GridModel::Selection selection = session_.grid().selection();
    using Kind = GridModel::Selection::Kind;
    if ((selection.kind == Kind::track || selection.kind == Kind::clip
         || selection.kind == Kind::empty_slot)
        && selection.track < project.tracks().size()) {
        const engine::Track& track = project.tracks()[selection.track];
        view.track = Target{session_.generation(), track.id};
        view.track_name = track.name;
        add(*view.track, track.modulators);
        if (const engine::PitchGateDevice* const device = track.pitch_gate()) {
            using enum engine::VoiceOutput;
            for (std::size_t voice = 0; voice < device->voices.size(); ++voice) {
                for (const engine::VoiceOutput output : {pitch, gate, velocity}) {
                    view.voices.push_back(
                        {.source = {.device = device->id, .voice = voice, .output = output},
                         .name = voice_name(voice, output)});
                    list(view.voices.back().source, view.voices.back().name);
                }
            }
        }
    }
    if (mapping()) {
        view.mapping = mapping_->source;
        view.mapping_source = full_name(project, mapping_->source);
    }
    if (const auto touched = session_.touched()) {
        const auto parameter = engine_.plugins().parameter(touched->device, touched->parameter);
        view.touched = TouchedView{
            .destination = *touched,
            .name = destination_name(*touched),
            .mappable = view.mapping && parameter && engine::is_destination(*parameter)};
    }
    if (!view.selected) {
        return view;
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
        if (amount.mode == engine::ModulationMode::offset) {
            shown.strength = amount.strength;
            const engine::DestinationAmounts movers =
                project.amounts_to(engine::AmountDestination{amount.id});
            shown.modulated = movers.offsets;
            shown.driven = movers.range;
            if (movers.any()) {
                shown.modulated_strength = engine_.modulated(engine::AmountDestination{amount.id});
            }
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
std::string ModulationModel::edit(std::string name, Make&& make, Gesture gesture, Delivery delivery)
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

std::string ModulationModel::add_lfo(const Target& target)
{
    if (find(target) == nullptr) {
        return track_gone;
    }
    return edit("Add LFO", [&]() -> std::string {
        engine::Project& project = session_.project();
        select(target.track ? project.add_lfo(*target.track) : project.add_lfo());
        return {};
    });
}

std::string ModulationModel::remove_lfo(const Target& target, engine::ModulatorId id)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    return edit("Remove LFO", [&]() -> std::string {
        session_.project().remove_lfo(id);
        if (mapping_ && mapping_->source == engine::ModulationSource{id}) {
            mapping_.reset();
        }
        return {};
    });
}

template <class Change>
std::string ModulationModel::change_lfo(const Target& target, engine::ModulatorId id,
                                        std::string name, Gesture gesture, Change&& change)
{
    if (std::string reason = missing(target, id); !reason.empty()) {
        return reason;
    }
    const engine::Lfo& now = session_.project().lfo(id);
    engine::Lfo changed = now;
    if (std::string reason = std::forward<Change>(change)(changed); !reason.empty()) {
        return reason;
    }
    if (changed == now) {
        return {};
    }
    return edit(
        std::move(name),
        [&]() -> std::string {
            session_.project().set_lfo(changed);
            return {};
        },
        gesture, Delivery::every(drag_interval));
}

std::string ModulationModel::set_lfo_rate(const Target& target, engine::ModulatorId id,
                                          double rate_hz, Gesture gesture)
{
    return change_lfo(target, id, "Change LFO Rate", gesture, [&](engine::Lfo& lfo) -> std::string {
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
    return change_lfo(target, id, "Change LFO Rate Range", {}, [&](engine::Lfo& lfo) -> std::string {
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
    return change_lfo(target, id, synced ? "Sync LFO" : "Unsync LFO", {},
                      [&](engine::Lfo& lfo) -> std::string {
                          lfo.synced = synced;
                          return {};
                      });
}

std::string ModulationModel::set_lfo_cycle(const Target& target, engine::ModulatorId id,
                                           engine::LfoCycle cycle)
{
    return change_lfo(target, id, "Change LFO Rate", {}, [&](engine::Lfo& lfo) -> std::string {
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
    if (session_.project().lfo(id).synced) {
        return "A synced LFO follows the transport.";
    }
    return engine_.retrigger_lfo(id) ? std::string{} : could_not;
}

std::string ModulationModel::set_lfo_waveform(const Target& target, engine::ModulatorId id,
                                              engine::LfoWaveform waveform)
{
    return change_lfo(target, id, "Change LFO Waveform", {}, [&](engine::Lfo& lfo) -> std::string {
        lfo.waveform = waveform;
        return {};
    });
}

std::string ModulationModel::set_lfo(const Target& target, engine::ModulatorId id,
                                     LfoSetting setting, double value, Gesture gesture)
{
    return change_lfo(target, id, "Change LFO " + lfo_setting_name(setting), gesture,
                      [&](engine::Lfo& lfo) -> std::string {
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
                              const LfoField field = field_of(setting);
                              lfo.*field.value = clamped / field.units;
                          }
                          return {};
                      });
}

std::string ModulationModel::set_lfo_hold(const Target& target, engine::ModulatorId id, bool hold)
{
    return change_lfo(target, id, hold ? "Hold LFO" : "Release LFO", {},
                      [&](engine::Lfo& lfo) -> std::string {
                          lfo.hold = hold;
                          return {};
                      });
}

// ---- Mapping ------------------------------------------------------------------

void ModulationModel::start_mapping(const engine::ModulationSource& source)
{
    select(source);
    mapping_ = Picked{session_.generation(), source};
}

bool ModulationModel::mapping() const
{
    return mapping_ && has(*mapping_);
}

std::string ModulationModel::click_track_volume(engine::TrackId track)
{
    return map_to(engine::TrackVolumeDestination{track}, track_gone);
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
    const engine::PluginParameterDestination destination{device, parameter};
    if (mapping() && session_.project().has(destination)) {
        const auto found = engine_.plugins().parameter(device, parameter);
        if (!found || !engine::is_destination(*found)) {
            mapping_.reset();
            return found ? "That parameter cannot be modulated."
                         : "The plugin has no such parameter, or is not loaded.";
        }
    }
    return map_to(destination, device_gone);
}

ParameterSource ModulationModel::parameter_source()
{
    ParameterSource source = parameters_of(engine_.plugins());
    source.modulation = [this](engine::DeviceId device, std::uint32_t parameter) {
        const engine::DestinationAmounts amounts = session_.project().amounts_to(
            engine::PluginParameterDestination{device, parameter});
        return ParameterSource::Modulation{
            .modulated = amounts.offsets,
            .driven = amounts.range,
            .value = amounts.any()
                         ? engine_.modulated(engine::PluginParameterDestination{device, parameter})
                         : std::nullopt};
    };
    source.mapping = [this] { return mapping(); };
    source.map = [this](engine::DeviceId device, std::uint32_t parameter) {
        return click_plugin_parameter(device, parameter);
    };
    return source;
}

std::string ModulationModel::click_amount(engine::AmountId id)
{
    const engine::ModulationAmount* const amount = find(id);
    if (mapping_ && amount != nullptr && amount->mode != engine::ModulationMode::offset) {
        mapping_.reset();
        return no_strength;
    }
    return map_to(engine::AmountDestination{id}, amount_gone);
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
        return std::holds_alternative<engine::ModulatorId>(picked.source) ? lfo_gone : voice_gone;
    }
    if (!session_.project().has(destination)) {
        return gone;
    }
    const std::optional<Reach> reach = reach_of(destination);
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
        "Change Mapping Range",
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
    if (session_.project().amounts_to(engine::AmountDestination{amount}).range) {
        return "A Range mapping sets that strength.";
    }
    if (std::isnan(strength)) {
        return "That is not a strength.";
    }
    const double clamped = std::clamp(strength, engine::ModulationAmount::min_strength,
                                      engine::ModulationAmount::max_strength);
    return edit(
        "Change Modulation Strength",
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
        "Change Modulation Curve",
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
    const double first = lfo_control_value(engine::Lfo{}, setting);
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

double ModulationModel::lfo_control_value(const engine::Lfo& lfo, LfoSetting setting)
{
    if (setting == LfoSetting::steps) {
        return std::max(lfo.steps, engine::Lfo::min_steps - 1);
    }
    const LfoField field = field_of(setting);
    return lfo.*field.value * field.units;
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

} // namespace evenflow::app
