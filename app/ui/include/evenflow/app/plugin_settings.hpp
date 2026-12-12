// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/plugin_scan.hpp>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

// What the user chose on the plugins page about where plugins are looked for
// (PLG-1), and what is kept in their settings folder between runs, beside the
// audio settings and never in a Project (PRJ-5): which of the standard folders
// are switched off, and the folders the user added, each with its own switch.
//
// The standard folders themselves are not stored: they come from the platform
// and the environment each run (engine::standard_plugin_folders()), so only the
// switches the user flipped are kept, by folder.
//
// And how plugins are spread over Sandbox processes (PLG-10): the mode, Shared
// until the user chooses another, and the plugins the user set to run alone,
// each by its format and id. A file written before these existed has neither
// and reads as Shared with none alone; a default is not written, so a file
// stays readable by an older version.
class PluginSettings {
public:
    // The folders to scan: the standard ones with the user's switches applied,
    // then the folders the user added, in the order they were added.
    [[nodiscard]] std::vector<engine::ScanFolder> folders(
        std::span<const engine::ScanFolder> standard) const;

    // Whether the user left the standard folder switched on.
    [[nodiscard]] bool standard_enabled(const std::filesystem::path& folder) const;
    void set_standard_enabled(const std::filesystem::path& folder, bool enabled);

    // The standard folders the user switched off.
    [[nodiscard]] const std::vector<std::filesystem::path>& switched_off() const noexcept
    {
        return switched_off_;
    }

    // The folders the user added.
    [[nodiscard]] const std::vector<engine::ScanFolder>& added() const noexcept { return added_; }
    // Adds a folder, switched on. False, changing nothing, if the path is
    // empty, holds a line break, or is already added or one of `standard`.
    bool add_folder(const std::filesystem::path& folder,
                    std::span<const engine::ScanFolder> standard);
    // Forgets an added folder. False if it was not one.
    bool remove_folder(const std::filesystem::path& folder);
    // Switches an added folder. False if it is not one.
    bool set_added_enabled(const std::filesystem::path& folder, bool enabled);

    // ---- Sandboxes (PLG-10) ----------------------------------------------------

    [[nodiscard]] engine::SandboxMode sandbox_mode() const noexcept { return sandbox_mode_; }
    void set_sandbox_mode(engine::SandboxMode mode) noexcept { sandbox_mode_ = mode; }
    // The plugins set to run alone, in the order they were set.
    [[nodiscard]] const std::vector<engine::PluginKey>& run_alone() const noexcept
    {
        return run_alone_;
    }
    [[nodiscard]] bool runs_alone(const engine::PluginKey& plugin) const;
    // Sets or clears a plugin's run-alone switch. Setting it twice is once.
    void set_run_alone(const engine::PluginKey& plugin, bool alone);

    friend bool operator==(const PluginSettings&, const PluginSettings&) = default;

private:
    std::vector<std::filesystem::path> switched_off_; // standard folders
    std::vector<engine::ScanFolder> added_;
    engine::SandboxMode sandbox_mode_ = engine::SandboxMode::shared;
    std::vector<engine::PluginKey> run_alone_;
};

// Whether two paths name the same folder as far as their text goes (trailing
// separators and "." parts do not count). Does not look at the disk.
[[nodiscard]] bool same_folder(const std::filesystem::path& a, const std::filesystem::path& b);

// The file the settings are kept in, in the app's settings folder.
[[nodiscard]] std::filesystem::path plugin_settings_file(
    const std::filesystem::path& settings_folder);

// The settings file's text, and the settings it holds. Unknown lines are
// ignored, so a newer file still loads. Returns nullopt (and says why in
// *error, when given) if the text is not valid settings.
[[nodiscard]] std::string to_text(const PluginSettings& settings);
[[nodiscard]] std::optional<PluginSettings> plugin_settings_from_text(
    std::string_view text, std::string* error = nullptr);

// Writes the file durably, creating the folder if needed. Returns false (and
// says why in *error) on failure; never throws.
bool save_plugin_settings(const std::filesystem::path& file, const PluginSettings& settings,
                          std::string* error = nullptr);
// Nullopt if the file is missing or invalid; *error says which, when given
// (empty for a missing file: that is not an error). Never throws.
[[nodiscard]] std::optional<PluginSettings> load_plugin_settings(
    const std::filesystem::path& file, std::string* error = nullptr);

} // namespace evenflow::app
