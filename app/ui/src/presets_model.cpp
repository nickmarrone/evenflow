// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/presets_model.hpp>

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <exception>
#include <system_error>
#include <utility>

namespace evenflow::app {

namespace {

constexpr const char* gone = "That is no longer in the Project.";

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

std::string PresetsModel::load(const Subject& subject, const std::string& name)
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
            session_.editor().edit("Load Preset", [&] {
                project.replace_settings(*id, preset.content,
                                         std::get<engine::ModulatorId>(preset.what));
            });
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
            const Gesture both = Gesture::start();
            session_.editor().edit(
                "Load Preset",
                [&] {
                    project.replace_settings(id, preset.content,
                                             std::get<engine::DeviceId>(preset.what));
                },
                both);
            session_.editor().load_plugin_state(id, *state, "Load Preset", both);
            return {};
        }
        session_.editor().edit("Load Preset",
                               [&] { replace_with(project, engine_.plugins(), id, preset); });
        return {};
    } catch (const std::exception& problem) {
        return "The preset \"" + name + "\" could not be loaded: " + problem.what();
    }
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

std::vector<PresetsModel::Group> PresetsModel::groups(bool instruments) const
{
    std::vector<Group> groups;
    std::error_code ec;
    for (std::filesystem::directory_iterator each(presets_, ec), end; !ec && each != end;
         each.increment(ec)) {
        Group group{.name = {}, .kind = engine::utf8(each->path().filename()), .presets = {}};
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
            if (engine::takes_instrument_position(device) != instruments) {
                continue;
            }
            if (const auto* const effect = std::get_if<engine::EffectDevice>(&device)) {
                group.name = engine::effect_type(effect->effect).name;
            } else if (const auto* const plugin = std::get_if<engine::PluginDevice>(&device)) {
                group.name = plugin->name
                             + (plugin->format == engine::PluginFormat::clap ? " (CLAP)"
                                                                             : " (VST3)");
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

} // namespace evenflow::app
