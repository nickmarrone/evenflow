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
        },
        destination);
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
