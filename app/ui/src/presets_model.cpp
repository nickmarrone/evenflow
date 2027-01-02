// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/presets_model.hpp>

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/built_in_presets.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <exception>
#include <system_error>
#include <utility>

namespace evenflow::app {

namespace {

constexpr const char* gone = "That is no longer in the Project.";
constexpr const char* no_such = "There is no such preset.";

const engine::BuiltInPreset* built_in(engine::EffectKind effect, const std::string& name)
{
    const auto presets = engine::built_in_presets(effect);
    const auto found = std::ranges::find(presets, name, &engine::BuiltInPreset::name);
    return found != presets.end() ? &*found : nullptr;
}

std::vector<std::string> built_in_names(engine::EffectKind effect)
{
    std::vector<std::string> names;
    for (const engine::BuiltInPreset& preset : engine::built_in_presets(effect)) {
        names.emplace_back(preset.name);
    }
    return names;
}

} // namespace

PresetsModel::PresetsModel(ProjectSession& session, engine::Engine& engine, ChainModel& chain,
                           const std::filesystem::path& settings_folder)
    : session_(session),
      engine_(engine),
      chain_(chain),
      presets_(settings_folder / "Presets"),
      defaults_(settings_folder / "Defaults")
{
}

PresetsModel::Subject PresetsModel::of(
    std::variant<engine::DeviceId, engine::ModulatorId> id) const
{
    return {.project = session_.generation(), .id = id};
}

const engine::Device* PresetsModel::device(const Subject& subject) const
{
    const auto* const id = std::get_if<engine::DeviceId>(&subject.id);
    if (id == nullptr || subject.project != session_.generation()) {
        return nullptr;
    }
    const engine::Track* const track = session_.project().track_with(*id);
    const engine::Device* const found = track != nullptr ? track->device(*id) : nullptr;
    return found != nullptr && engine::has_presets(*found) ? found : nullptr;
}

const engine::Modulator* PresetsModel::modulator(const Subject& subject) const
{
    const auto* const id = std::get_if<engine::ModulatorId>(&subject.id);
    return id != nullptr && subject.project == session_.generation()
               ? session_.project().find_modulator(*id)
               : nullptr;
}

std::string PresetsModel::kind_of(const Subject& subject) const
{
    if (const engine::Device* const found = device(subject)) {
        return engine::preset_kind(*found);
    }
    const engine::Modulator* const found = modulator(subject);
    return found != nullptr ? engine::preset_kind(*found) : std::string();
}

std::vector<engine::PresetEntry> PresetsModel::presets_for(const Subject& subject) const
{
    const std::string kind = kind_of(subject);
    return kind.empty() ? std::vector<engine::PresetEntry>{} : engine::presets_in(presets_, kind);
}

std::string PresetsModel::name_refused(const std::string& name) const
{
    return engine::preset_name_refused(name);
}

bool PresetsModel::exists(const Subject& subject, const std::string& name) const
{
    std::error_code ignored;
    return name_refused(name).empty()
           && std::filesystem::exists(presets_ / kind_of(subject) / engine::path_from_utf8(name),
                                      ignored);
}

std::string PresetsModel::write(const Subject& subject, const std::filesystem::path& folder)
{
    try {
        if (const engine::Device* const found = device(subject)) {
            engine::PluginHost& plugins = engine_.plugins();
            const engine::Preset preset = engine::make_preset(
                session_.project(), engine::id_of(*found),
                [&plugins](engine::DeviceId id) { return plugins.states_to_copy(id); });
            const auto own = preset.states.find(std::get<engine::DeviceId>(preset.what));
            if (own != preset.states.end() && !own->second.present) {
                return "The plugin gives no settings to save.";
            }
            engine::write_preset(folder, preset);
            return {};
        }
        if (const engine::Modulator* const found = modulator(subject)) {
            engine::write_preset(folder, engine::make_preset(session_.project(), found->id));
            return {};
        }
        return gone;
    } catch (const std::exception& problem) {
        return std::string("The preset could not be saved: ") + problem.what();
    }
}

std::string PresetsModel::save(const Subject& subject, const std::string& name)
{
    if (std::string refused = name_refused(name); !refused.empty()) {
        return refused;
    }
    const std::string kind = kind_of(subject);
    return kind.empty() ? gone
                        : write(subject, presets_ / kind / engine::path_from_utf8(name));
}

std::string PresetsModel::rename(const Subject& subject, const std::string& from,
                                 const std::string& to)
{
    for (const std::string& name : {from, to}) {
        if (std::string refused = name_refused(name); !refused.empty()) {
            return refused;
        }
    }
    const std::string kind = kind_of(subject);
    return kind.empty() ? gone
                        : rename_own_file(presets_ / kind / engine::path_from_utf8(from),
                                          presets_ / kind / engine::path_from_utf8(to));
}

std::string PresetsModel::remove(const Subject& subject, const std::string& name,
                                 const Trash& trash)
{
    if (std::string refused = name_refused(name); !refused.empty()) {
        return refused;
    }
    const std::string kind = kind_of(subject);
    return kind.empty() ? gone
                        : remove_own_file(presets_ / kind / engine::path_from_utf8(name), trash);
}

std::string PresetsModel::load(const Subject& subject, const std::string& name,
                               Gesture gesture)
{
    const std::string kind = kind_of(subject);
    if (kind.empty()) {
        return gone;
    }
    if (std::string refused = name_refused(name); !refused.empty()) {
        return refused;
    }
    try {
        const engine::Preset preset =
            engine::read_preset(presets_ / kind / engine::path_from_utf8(name));
        const std::string its = preset.device() != nullptr
                                    ? engine::preset_kind(*preset.device())
                                    : engine::preset_kind(*preset.modulator());
        if (its != kind) {
            return "That is a preset for something else.";
        }
        engine::Project& project = session_.project();
        if (const auto* const id = std::get_if<engine::ModulatorId>(&subject.id)) {
            session_.editor().edit(played("Load Preset"), [&] {
                project.replace_settings(*id, preset.content,
                                         std::get<engine::ModulatorId>(preset.what));
            }, gesture);
            return {};
        }
        const auto id = std::get<engine::DeviceId>(subject.id);
        if (std::holds_alternative<engine::PluginDevice>(*device(subject))) {
            const auto state =
                states_in(preset)(std::get<engine::DeviceId>(preset.what)).present;
            if (!state) {
                return "That preset has no settings for the plugin.";
            }
            // What its panel shows is in the document, the rest is not: one step for both.
            const Gesture both = gesture ? gesture : Gesture::start();
            session_.editor().edit(
                played("Load Preset"),
                [&] {
                    project.replace_settings(id, preset.content,
                                             std::get<engine::DeviceId>(preset.what));
                },
                both);
            session_.editor().load_plugin_state(id, *state, "Load Preset", both);
            return {};
        }
        // That of a Stack puts other Devices in it; any other is settings.
        const bool stack = std::holds_alternative<engine::StackDevice>(*device(subject));
        return session_.editor().edit(
            stack ? EditName("Load Preset") : played("Load Preset"),
            [&] { replace_with(project, engine_.plugins(), id, preset); }, gesture);
    } catch (const std::exception& problem) {
        return "The preset \"" + name + "\" could not be loaded: " + problem.what();
    }
}

std::vector<std::string> PresetsModel::built_in_for(const Subject& subject) const
{
    const engine::Device* const found = device(subject);
    const auto* const effect =
        found != nullptr ? std::get_if<engine::EffectDevice>(found) : nullptr;
    return effect != nullptr ? built_in_names(effect->effect) : std::vector<std::string>{};
}

std::string PresetsModel::load_built_in(const Subject& subject, const std::string& name,
                                        Gesture gesture)
{
    const engine::Device* const found = device(subject);
    const auto* const effect =
        found != nullptr ? std::get_if<engine::EffectDevice>(found) : nullptr;
    if (effect == nullptr) {
        return gone;
    }
    const engine::BuiltInPreset* const preset = built_in(effect->effect, name);
    if (preset == nullptr) {
        return no_such;
    }
    engine::Project& project = session_.project();
    const engine::DeviceId id = effect->id;
    session_.editor().edit(played("Load Preset"), [&] {
        project.change_device<engine::EffectDevice>(
            project.track_with(id)->id, id, [&](engine::EffectDevice& changed) {
                if (changed.other.empty()) {
                    changed.other = changed.values; // the other state stays as it is (DEV-1)
                }
                changed.values = engine::settings_of(changed.effect, *preset, changed.values);
            });
    }, gesture);
    return {};
}

std::string PresetsModel::add_built_in(const ChainModel::Target& target, const std::string& kind,
                                       const std::string& name)
{
    const auto types = engine::effect_types();
    const auto type = std::ranges::find(types, kind, &engine::EffectType::key);
    const engine::BuiltInPreset* const preset =
        type != types.end() ? built_in(type->kind, name) : nullptr;
    return preset != nullptr ? chain_.add_built_in_preset(target, type->kind, *preset) : no_such;
}

std::string PresetsModel::save_as_default(const Subject& subject)
{
    const std::string kind = kind_of(subject);
    return kind.empty() ? gone : write(subject, defaults_ / kind);
}

std::string PresetsModel::forget_default(const Subject& subject)
{
    const std::string kind = kind_of(subject);
    if (kind.empty()) {
        return gone;
    }
    std::error_code ec;
    std::filesystem::remove_all(defaults_ / kind, ec);
    return ec ? "The default could not be deleted: " + ec.message() : std::string();
}

bool PresetsModel::has_default(const Subject& subject) const
{
    const std::string kind = kind_of(subject);
    std::error_code ignored;
    return !kind.empty() && std::filesystem::exists(defaults_ / kind, ignored);
}

std::optional<engine::Preset> PresetsModel::default_for(const std::string& kind) const
{
    try {
        std::error_code ignored;
        if (kind.empty() || !std::filesystem::exists(defaults_ / kind, ignored)) {
            return std::nullopt;
        }
        engine::Preset preset = engine::read_preset(defaults_ / kind);
        const std::string its = preset.device() != nullptr
                                    ? engine::preset_kind(*preset.device())
                                    : engine::preset_kind(*preset.modulator());
        return its == kind ? std::optional(std::move(preset)) : std::nullopt;
    } catch (const std::exception&) {
        return std::nullopt; // a new device is then as Evenflow makes it
    }
}

std::vector<PresetsModel::Group> PresetsModel::groups(Of which) const
{
    const bool instruments = which == Of::instruments;
    const bool notes = which == Of::midi_effects;
    std::vector<Group> groups;
    if (!instruments) {
        for (const engine::EffectType& type : engine::effect_types()) {
            if (type.instrument || type.notes != notes) {
                continue;
            }
            groups.push_back({.name = std::string(type.name),
                              .kind = std::string(type.key),
                              .presets = {},
                              .built_in = built_in_names(type.kind)});
        }
    }
    std::error_code ec;
    for (std::filesystem::directory_iterator each(presets_, ec), end; !ec && each != end;
         each.increment(ec)) {
        Group group{.name = {}, .kind = engine::utf8(each->path().filename()), .presets = {},
                    .built_in = {}};
        if (group.kind.starts_with("modulator-")) {
            continue;
        }
        try {
            group.presets = engine::presets_in(presets_, group.kind);
            std::erase_if(group.presets, [](const engine::PresetEntry& entry) {
                return !entry.unreadable.empty();
            });
            if (group.presets.empty()) {
                continue;
            }
            const engine::Preset one = engine::read_preset(group.presets.front().folder);
            const engine::Device& device = *one.device();
            if (engine::takes_instrument_position(device) != instruments
                || engine::is_midi_effect(device) != notes) {
                continue;
            }
            if (const auto known = std::ranges::find(groups, group.kind, &Group::kind);
                known != groups.end()) {
                known->presets = std::move(group.presets);
                continue;
            }
            if (const auto* const plugin = std::get_if<engine::PluginDevice>(&device)) {
                group.name = plugin->name
                             + (plugin->format == engine::PluginFormat::clap ? " (CLAP)"
                                                                             : " (VST3)");
            } else if (const auto* const effect = std::get_if<engine::EffectDevice>(&device)) {
                group.name = engine::effect_type(effect->effect).name;
            } else {
                group.name = instruments ? "Instrument Stack" : "Effect Stack";
            }
        } catch (const std::exception&) {
            continue; // changed under our hands
        }
        groups.push_back(std::move(group));
    }
    std::ranges::sort(groups, {}, &Group::name);
    return groups;
}

std::string PresetsModel::add(const ChainModel::Target& target, const std::string& kind,
                              const std::string& name)
{
    try {
        const engine::Preset preset =
            engine::read_preset(presets_ / engine::path_from_utf8(kind)
                                / engine::path_from_utf8(name));
        return preset.device() != nullptr ? chain_.add_preset(target, preset)
                                          : "That is not a preset of a device.";
    } catch (const std::exception& problem) {
        return "The preset \"" + name + "\" could not be loaded: " + problem.what();
    }
}

std::string PresetsModel::load(const Subject& subject, const engine::PluginPreset& preset,
                               Gesture gesture)
{
    const engine::Device* const found = device(subject);
    const auto* const plugin =
        found != nullptr ? std::get_if<engine::PluginDevice>(found) : nullptr;
    if (plugin == nullptr) {
        return found == nullptr ? gone : "That is a preset for something else.";
    }
    if (plugin->format != preset.format || plugin->plugin_id != preset.plugin) {
        return "That is a preset for something else.";
    }
    try {
        session_.editor().load_plugin_state(plugin->id, engine::state_for(preset), "Load Preset",
                                            gesture ? gesture : Gesture::start());
        return {};
    } catch (const std::exception& problem) {
        return problem.what();
    }
}

std::string PresetsModel::add(const ChainModel::Target& target, const engine::PluginInfo& plugin,
                              const engine::PluginPreset& preset)
{
    if (plugin.format != preset.format || plugin.id != preset.plugin) {
        return "That is a preset for something else.";
    }
    try {
        const std::string state = engine::state_for(preset);
        const bool instrument = engine::is_instrument(plugin);
        engine::Project project({}, 1);
        const engine::TrackId track =
            instrument ? project.add_midi_track("Preset") : project.add_audio_track("Preset");
        const engine::DeviceId id = project.add_device(
            track, engine::PluginDevice{.role = instrument ? engine::PluginRole::instrument
                                                           : engine::PluginRole::effect,
                                        .format = plugin.format,
                                        .plugin_id = plugin.id,
                                        .name = plugin.name});
        return chain_.add_preset(target,
                                 engine::make_preset(project, id, [&state](engine::DeviceId) {
                                     return engine::PluginStates{.present = state};
                                 }));
    } catch (const std::exception& problem) {
        return problem.what();
    }
}

} // namespace evenflow::app
