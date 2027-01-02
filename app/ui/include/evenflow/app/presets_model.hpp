// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/preset_use.hpp>
#include <evenflow/app/own_files.hpp>
#include <evenflow/engine/plugin_presets.hpp>
#include <evenflow/engine/preset.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace evenflow::engine {
class Engine;
}

namespace evenflow::app {

class ProjectSession;

// The user's presets of devices, plugins, Stacks and Modulators, and the defaults for new
// ones (DEV-3 to DEV-6), in the folders `Presets` and `Defaults` of the app's settings.
//
// Nothing here throws. What can go wrong is returned as a message for the user, empty if
// nothing did. UI thread only. What it is given must outlive it.
class PresetsModel {
public:
    PresetsModel(ProjectSession& session, engine::Engine& engine, ChainModel& chain,
                 const std::filesystem::path& settings_folder);

    // A device or a Modulator of the Project that was open when this was made.
    struct Subject {
        std::uint64_t project = 0;
        std::variant<engine::DeviceId, engine::ModulatorId> id;
    };
    [[nodiscard]] Subject of(std::variant<engine::DeviceId, engine::ModulatorId> id) const;

    // Which presets are for it, as Group::kind has it. Empty if it is gone.
    [[nodiscard]] std::string kind_of(const Subject& subject) const;

    // The presets for a thing of its kind, by name, those that cannot be read included.
    [[nodiscard]] std::vector<engine::PresetEntry> presets_for(const Subject& subject) const;
    // Why it cannot be saved under this name; empty if it can.
    [[nodiscard]] std::string name_refused(const std::string& name) const;
    [[nodiscard]] bool exists(const Subject& subject, const std::string& name) const;

    // Saves its settings as they are now, in place of a preset of the same name.
    std::string save(const Subject& subject, const std::string& name);
    // Another name for one of its presets, and taking one away (DEV-10).
    std::string rename(const Subject& subject, const std::string& from, const std::string& to);
    std::string remove(const Subject& subject, const std::string& name, const Trash& trash);
    // Gives it the settings of a preset, as one undo step; so is one after the other with a
    // gesture (BRW-7).
    std::string load(const Subject& subject, const std::string& name, Gesture gesture = {});

    // The presets that come with a built-in effect, by name (DEV-7), and giving it the
    // settings of one, as one undo step. Its Mix stays, since that goes by where it is.
    [[nodiscard]] std::vector<std::string> built_in_for(const Subject& subject) const;
    std::string load_built_in(const Subject& subject, const std::string& name,
                              Gesture gesture = {});

    // Makes its settings those that a new one of its kind starts with, or these Evenflow's or
    // the plugin's own again (DEV-6).
    std::string save_as_default(const Subject& subject);
    std::string forget_default(const Subject& subject);
    [[nodiscard]] bool has_default(const Subject& subject) const;
    [[nodiscard]] std::optional<engine::Preset> default_for(const std::string& kind) const;

    // The presets that can be added to a chain, by what they are for: Instruments, or effects.
    struct Group {
        std::string name; // such as "Utility"
        std::string kind;
        std::vector<engine::PresetEntry> presets; // those that can be read
        std::vector<std::string> built_in; // those that come with the effect, by name
    };
    enum class Of { instruments, effects, midi_effects };
    [[nodiscard]] std::vector<Group> groups(Of which) const;
    // Adds an effect from one of the presets that come with it, as one undo step.
    std::string add_built_in(const ChainModel::Target& target, const std::string& kind,
                             const std::string& name);
    // Adds a device from a preset, as one undo step.
    std::string add(const ChainModel::Target& target, const std::string& kind,
                    const std::string& name);

    // Loads a preset that a plugin keeps itself onto a plugin it is for, or adds `plugin` with
    // it, each as one undo step (BRW-9).
    std::string load(const Subject& subject, const engine::PluginPreset& preset,
                     Gesture gesture = {});
    std::string add(const ChainModel::Target& target, const engine::PluginInfo& plugin,
                    const engine::PluginPreset& preset);

private:
    [[nodiscard]] const engine::Device* device(const Subject& subject) const;
    [[nodiscard]] const engine::Modulator* modulator(const Subject& subject) const;
    std::string write(const Subject& subject, const std::filesystem::path& folder);

    ProjectSession& session_;
    engine::Engine& engine_;
    ChainModel& chain_;
    std::filesystem::path presets_;
    std::filesystem::path defaults_;
};

} // namespace evenflow::app
