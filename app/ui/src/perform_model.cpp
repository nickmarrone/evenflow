// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/perform_model.hpp>

#include <evenflow/app/find.hpp>
#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <utility>
#include <variant>

namespace evenflow::app {

namespace {

const char* const gone = "That control is no longer in the Project.";

template <class... Each>
struct Overloaded : Each... {
    using Each::operator()...;
};

// The place of an effect's Freeze among its settings.
std::optional<std::size_t> freeze_of(engine::EffectKind kind)
{
    switch (kind) {
    case engine::EffectKind::delay: return engine::DelaySetting::freeze;
    case engine::EffectKind::reverb: return engine::ReverbSetting::freeze;
    default: return std::nullopt;
    }
}

const char* kind_of(const engine::Track& track)
{
    if (track.id == engine::main_track) {
        return "";
    }
    switch (track.kind) {
    case engine::TrackKind::audio: return "Audio Track";
    case engine::TrackKind::midi: return "MIDI Track";
    case engine::TrackKind::group: return "Group";
    case engine::TrackKind::return_track: return "Return";
    }
    return "";
}

} // namespace

PerformModel::PerformModel(ProjectSession& session, engine::Engine& engine, MixerModel& mixer,
                           ChainModel& chain, ModulationModel& modulation)
    : session_(session), engine_(engine), mixer_(mixer), chain_(chain), modulation_(modulation),
      parameters_(modulation.parameter_source())
{
}

const engine::Track* PerformModel::selected() const
{
    using Kind = GridModel::Selection::Kind;
    const GridModel::Selection selection = session_.grid().selection();
    const engine::Project& project = session_.project();
    if (selection.kind == Kind::main) {
        return &project.main();
    }
    const bool on_track = selection.kind == Kind::track || selection.kind == Kind::clip
                          || selection.kind == Kind::empty_slot;
    return on_track && selection.track < project.tracks().size()
               ? &project.tracks()[selection.track]
               : nullptr;
}

std::optional<PerformModel::TrackHead> PerformModel::track() const
{
    const engine::Track* const track = selected();
    if (track == nullptr) {
        return std::nullopt;
    }
    const bool main = track->id == engine::main_track;
    return TrackHead{.track = track->id,
                     .name = main ? "Main" : track->name,
                     .kind = kind_of(*track),
                     .colour = track->colour};
}

std::optional<PerformModel::Control>
PerformModel::control_of(const engine::ModulationDestination& destination, bool mapping) const
{
    auto known = modulation_.control(destination);
    if (!known) {
        return std::nullopt;
    }
    Control control{.destination = destination,
                    .name = std::move(known->name),
                    .full_name = modulation_.destination_name(destination),
                    .control = std::move(known->control),
                    .value = known->value,
                    .modulation = known->modulation,
                    .macro = std::holds_alternative<engine::MacroDestination>(destination),
                    .mappable = mapping};
    if (known->setting != nullptr) {
        using Type = engine::EffectSetting::Type;
        control.is_switch = known->setting->type == Type::flag;
        for (const engine::EffectSettingChoice& choice : known->setting->choices) {
            control.choices.emplace_back(choice.name);
        }
        control.mappable = mapping && known->setting->modulated;
    } else if (std::holds_alternative<engine::TrackMuteDestination>(destination)) {
        control.is_switch = true;
    } else if (const auto* const layer =
                   std::get_if<engine::LayerSettingDestination>(&destination)) {
        control.is_switch = layer->setting == engine::LayerSetting::mute;
    }
    return control;
}

std::vector<PerformModel::Control> PerformModel::controls() const
{
    std::vector<Control> controls;
    const engine::Track* const track = selected();
    if (track == nullptr) {
        return controls;
    }
    const bool mapping = modulation_.mapping();
    const auto add = [&](const engine::ModulationDestination& destination) {
        if (auto control = control_of(destination, mapping)) {
            controls.push_back(std::move(*control));
        }
    };
    const auto stack = std::ranges::find_if(track->devices, [](const engine::Device& device) {
        return std::holds_alternative<engine::StackDevice>(device);
    });
    const engine::StackDevice* const first =
        stack != track->devices.end() ? &std::get<engine::StackDevice>(*stack) : nullptr;
    const auto of_first = [first](const engine::ModulationDestination& destination) {
        const auto* const macro = std::get_if<engine::MacroDestination>(&destination);
        return macro != nullptr && first != nullptr
               && std::ranges::count(first->macros, macro->macro, &engine::Macro::id) != 0;
    };
    if (first != nullptr) {
        for (const engine::Macro& macro : first->macros) {
            add(engine::MacroDestination{macro.id});
        }
    }
    for (const engine::ModulationDestination& destination : track->perform_controls) {
        if (!of_first(destination)) { // it is there already
            add(destination);
        }
    }
    return controls;
}

std::vector<PerformModel::DeviceTile> PerformModel::devices() const
{
    std::vector<DeviceTile> tiles;
    const engine::Track* const track = selected();
    if (track == nullptr) {
        return tiles;
    }
    for (const engine::Device& device : track->devices) {
        std::visit(
            [&](const auto& each) {
                using Kind = std::decay_t<decltype(each)>;
                DeviceTile tile{.id = each.id,
                                .name = device_name(device),
                                .on = std::nullopt,
                                .frozen = std::nullopt};
                if constexpr (requires { each.enabled; }) {
                    tile.on = each.enabled;
                    tile.holds_sound = true;
                }
                if constexpr (std::is_same_v<Kind, engine::EffectDevice>) {
                    if (const auto freeze = freeze_of(each.effect)) {
                        const auto setting = modulation_.control(
                            engine::EffectSettingDestination{each.id, *freeze});
                        tile.frozen = setting && setting->value >= 0.5;
                    }
                }
                tiles.push_back(std::move(tile));
            },
            device);
    }
    return tiles;
}

ChainModel::Target
PerformModel::target_of(const engine::ModulationDestination& destination) const
{
    return {.project = session_.generation(),
            .track = session_.project().track_of(destination).value_or(engine::TrackId{})};
}

std::string PerformModel::set(const engine::ModulationDestination& destination, double value,
                              Gesture gesture)
{
    if (std::isnan(value) || !session_.project().has(destination)) {
        return gone;
    }
    const ChainModel::Target target = target_of(destination);
    const double own = modulation_.own_value(destination, value);
    const auto position = mixer_.track_position(target.track);
    const auto on_strip = [&](auto&& set_it) {
        return position ? set_it(*position) : std::string(gone);
    };
    return std::visit(
        Overloaded{
            [&](const engine::MainVolumeDestination&) {
                mixer_.set_main_volume_db(own, gesture);
                return std::string();
            },
            [&](const engine::CrossfaderDestination&) {
                mixer_.set_crossfader(own, gesture);
                return std::string();
            },
            [&](const engine::GrooveAmountDestination&) {
                mixer_.set_groove_amount(own, gesture);
                return std::string();
            },
            [&](const engine::TrackVolumeDestination&) {
                return on_strip([&](std::size_t track) {
                    return mixer_.set_volume_db(track, own,
                                                gesture);
                });
            },
            [&](const engine::TrackPanDestination&) {
                return on_strip(
                    [&](std::size_t track) { return mixer_.set_pan(track, own, gesture); });
            },
            [&](const engine::TrackMuteDestination&) {
                return on_strip(
                    [&](std::size_t track) { return mixer_.set_mute(track, own >= 0.5); });
            },
            [&](const engine::SendLevelDestination& send) {
                return on_strip([&](std::size_t track) {
                    return mixer_.set_send_level(track, send.to,
                                                 own, gesture);
                });
            },
            [&](const engine::CvLevelDestination& level) {
                return chain_.set_cv_level(target, level.device, value, gesture);
            },
            [&](const engine::EffectSettingDestination& setting) {
                return chain_.set_effect_setting(target, setting.device, setting.setting, value,
                                                 gesture);
            },
            [&](const engine::LayerSettingDestination& layer) {
                switch (layer.setting) {
                case engine::LayerSetting::volume:
                    return chain_.set_layer_volume(target, layer.layer, own, gesture);
                case engine::LayerSetting::pan:
                    return chain_.set_layer_pan(target, layer.layer, own, gesture);
                case engine::LayerSetting::mute:
                    return chain_.set_layer_mute(target, layer.layer, own >= 0.5);
                }
                return std::string(gone);
            },
            [&](const engine::LayerSelectorDestination& selector) {
                return chain_.set_layer_selector(target, selector.stack, value, gesture);
            },
            [&](const engine::MacroDestination& macro) {
                return modulation_.set_macro_value(
                    macro.macro, 100.0 * own, gesture);
            },
            [&](const engine::AmountDestination& amount) {
                return modulation_.set_strength(
                    amount.amount, own, gesture);
            },
            [&](const engine::ModulatorSettingDestination& setting) {
                return modulation_.set_setting(setting.modulator, setting.setting,
                                               own, gesture);
            },
            [&](const engine::PluginParameterDestination& parameter) {
                // As the parameter panel does.
                if (parameters_.take_over(parameter.device, parameter.parameter, value)
                    || parameters_.edit(parameter.device, parameter.parameter, value, gesture)) {
                    return std::string();
                }
                return std::string("The plugin is not running, so the value was not sent.");
            },
            [](const engine::VoicePitchDestination&) { return std::string(gone); },
            [](const engine::NotesJackDestination&) { return std::string(gone); },
        },
        destination);
}

void PerformModel::follow_controllers(std::chrono::steady_clock::time_point now)
{
    // With this call the controllers let go of what they moved before it, so that has to have
    // reached the engine.
    if (session_.editor().holds_something()) {
        return;
    }
    for (const engine::ControlMove& move : engine_.controllers().take_moves()) {
        if (!turn_ || now - turned_ > turn_pause) {
            turn_ = Gesture::start();
        }
        turned_ = now;
        // What refuses it stays where it was, and is let go of too.
        (void)set(move.destination, modulation_.control_value(move.destination, move.value),
                  turn_);
    }
}

std::string PerformModel::map(const engine::ModulationDestination& destination)
{
    return modulation_.click(destination);
}

std::string PerformModel::set_device_on(engine::DeviceId device, bool on)
{
    const engine::Track* const track = session_.project().track_with(device);
    return track == nullptr
               ? std::string("That Device is no longer in the Project.")
               : chain_.set_device_enabled({.project = session_.generation(), .track = track->id},
                                           device, on);
}

std::string PerformModel::set_frozen(engine::DeviceId device, bool frozen)
{
    const engine::Track* const track = session_.project().track_with(device);
    const auto* const effect =
        track != nullptr ? track->device<engine::EffectDevice>(device) : nullptr;
    const auto freeze = effect != nullptr ? freeze_of(effect->effect) : std::nullopt;
    return freeze ? set(engine::EffectSettingDestination{device, *freeze}, frozen ? 1.0 : 0.0)
                  : std::string("That Device cannot be frozen.");
}

std::string PerformModel::clear_sound(engine::DeviceId device)
{
    const engine::Track* const track = session_.project().track_with(device);
    return track != nullptr && engine_.clear_sound(track->id, device)
               ? std::string()
               : std::string("The sound could not be cleared.");
}

std::string PerformModel::clear_sound()
{
    const engine::Track* const track = selected();
    return track != nullptr && engine_.clear_sound(track->id)
               ? std::string()
               : std::string("The sound could not be cleared.");
}

namespace {

// Whether anything of `from` can be heard through `into`.
bool goes_into(const engine::Track& from, const engine::Track& into)
{
    using Kind = engine::AudioOutput::Kind;
    if (into.audio_input.track == from.id) {
        return true;
    }
    if (from.audio_output.kind == Kind::track ? from.audio_output.track == into.id
                                              : from.audio_output.kind == Kind::main_or_group
                                                    && from.group == into.id) {
        return true;
    }
    return std::ranges::any_of(from.sends, [&](const engine::Send& send) {
        return send.to == into.id && std::isfinite(send.level_db);
    });
}

} // namespace

bool PerformModel::is_fed(const engine::Track& track) const
{
    const std::vector<engine::Track>& tracks = session_.project().tracks();
    if (track.id == engine::main_track) {
        return std::ranges::any_of(tracks, [this](const engine::Track& each) {
            return engine_.playback(each.id).clip || mixer_.sounds(each.id);
        });
    }
    if (engine_.playback(track.id).clip) {
        return true;
    }
    // Back along the ways into it, each track once: they can go in a loop.
    std::vector<const engine::Track*> into{&track};
    for (std::size_t n = 0; n < into.size(); ++n) {
        for (const engine::Track& from : tracks) {
            if (std::ranges::find(into, &from) != into.end() || from.id == track.id
                || !goes_into(from, *into[n])) {
                continue;
            }
            if (engine_.playback(from.id).clip || mixer_.sounds(from.id)) {
                return true;
            }
            into.push_back(&from);
        }
    }
    return false;
}

void PerformModel::list_devices(const engine::Track& track, std::vector<Still>& into) const
{
    const auto now = [this](engine::DeviceId device, std::size_t setting) {
        const auto control =
            modulation_.control(engine::EffectSettingDestination{device, setting});
        return control ? control->modulation.now.value_or(control->value) : 0.0;
    };
    for (const engine::EffectDevice* const effect : track.devices_of<engine::EffectDevice>()) {
        const auto freeze = freeze_of(effect->effect);
        if (!effect->enabled || !freeze) {
            continue;
        }
        Still still{.track = track.id,
                    .device = effect->id,
                    .name = track.id == engine::main_track ? "Main" : track.name,
                    .what = device_name(*effect)};
        const bool frozen = now(effect->id, *freeze) >= 0.5;
        if (frozen) {
            still.what += ", frozen";
        }
        if (effect->effect == engine::EffectKind::delay) {
            const double feedback = now(effect->id, engine::DelaySetting::feedback);
            still.grows = feedback >= 100.0;
            if (still.grows) {
                still.what += ", " + std::to_string(std::lround(feedback)) + "% feedback";
            }
        }
        if (frozen || still.grows) {
            into.push_back(std::move(still));
        }
    }
}

std::vector<PerformModel::Still> PerformModel::still_sounding(double seconds)
{
    std::vector<Still> list;
    std::vector<Ringing> ringing;
    const auto look_at = [&](const engine::Track& track) {
        const std::size_t before = list.size();
        list_devices(track, list);
        const auto known = std::ranges::find(ringing_, track.id, &Ringing::track);
        Ringing now = known != ringing_.end() ? *known : Ringing{.track = track.id};
        if (is_fed(track)) {
            return;
        }
        if (mixer_.sounds(track.id)) {
            now.sounded += seconds;
            now.silent = 0.0;
        } else if ((now.silent += seconds) >= quiet_after) {
            return;
        }
        ringing.push_back(now);
        if (list.size() == before && now.sounded >= rings_after) {
            list.push_back({.track = track.id,
                            .name = track.id == engine::main_track ? "Main" : track.name,
                            .what = "rings out"});
        }
    };
    for (const engine::Track& track : session_.project().tracks()) {
        look_at(track);
    }
    look_at(session_.project().main());
    ringing_ = std::move(ringing);
    return list;
}

std::string PerformModel::clear(const Still& still)
{
    if (still.device == engine::DeviceId{}) {
        return engine_.clear_sound(still.track) ? std::string()
                                                : std::string("The sound could not be cleared.");
    }
    const engine::Track* const track = session_.project().track_with(still.device);
    const auto* const effect =
        track != nullptr ? track->device<engine::EffectDevice>(still.device) : nullptr;
    const auto freeze = effect != nullptr ? freeze_of(effect->effect) : std::nullopt;
    if (freeze) {
        const auto frozen =
            modulation_.control(engine::EffectSettingDestination{still.device, *freeze});
        if (frozen && frozen->value >= 0.5) {
            if (std::string reason = set_frozen(still.device, false); !reason.empty()) {
                return reason;
            }
        }
    }
    return clear_sound(still.device);
}

std::optional<engine::TrackId>
PerformModel::place_of(const engine::ModulationDestination& destination) const
{
    if (const auto own = session_.project().track_of(destination)) {
        return own;
    }
    const engine::Track* const track = selected();
    return track != nullptr ? std::optional(track->id) : std::nullopt;
}

PerformModel::Choice PerformModel::choice(const engine::ModulationDestination& destination) const
{
    const engine::Project& project = session_.project();
    if (std::holds_alternative<engine::VoicePitchDestination>(destination)
        || !project.has(destination)) {
        return {};
    }
    Choice choice{.offered = true, .shown = project.shown_in_perform(destination)};
    if (choice.shown) {
        return choice;
    }
    const auto place = place_of(destination);
    if (!place) {
        choice.why_not = "Select a track first";
        return choice;
    }
    const engine::Track* track = &project.main();
    for (const engine::Track& each : project.tracks()) {
        track = each.id == *place ? &each : track;
    }
    if (track->perform_controls.size() >= engine::Project::max_perform_controls) {
        choice.why_not = "The track shows as many as it can";
    }
    return choice;
}

std::string PerformModel::show_in_perform(const engine::ModulationDestination& destination,
                                          bool show)
{
    engine::Project& project = session_.project();
    const auto place = place_of(destination);
    if (!project.has(destination) || !place) {
        return gone;
    }
    try {
        session_.editor().edit(show ? "Show in Perform" : "Take Out of Perform", [&] {
            if (show) {
                project.show_in_perform(*place, destination);
            } else {
                project.hide_in_perform(destination);
            }
        });
    } catch (const std::invalid_argument&) {
        return "A track can show "
               + std::to_string(engine::Project::max_perform_controls) + " controls in Perform.";
    }
    return {};
}

} // namespace evenflow::app
