// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_settings.hpp>

#include "settings_text.hpp"

#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <sstream>
#include <utility>

namespace evenflow::app {

namespace {

constexpr SettingsFormat file_format{"evenflow-plugin-settings", 1, "plugin settings"};

std::filesystem::path normal(const std::filesystem::path& folder)
{
    std::filesystem::path result = folder.lexically_normal();
    if (!result.has_filename() && result.has_parent_path()) {
        result = result.parent_path(); // "/a/b/" is "/a/b"
    }
    return result;
}

} // namespace

bool same_folder(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return normal(a) == normal(b);
}

std::vector<engine::ScanFolder> PluginSettings::folders(
    std::span<const engine::ScanFolder> standard) const
{
    std::vector<engine::ScanFolder> all(standard.begin(), standard.end());
    for (engine::ScanFolder& folder : all) {
        folder.enabled = folder.enabled && standard_enabled(folder.path);
    }
    all.insert(all.end(), added_.begin(), added_.end());
    return all;
}

bool PluginSettings::standard_enabled(const std::filesystem::path& folder) const
{
    return std::ranges::none_of(
        switched_off_, [&](const std::filesystem::path& off) { return same_folder(off, folder); });
}

void PluginSettings::set_standard_enabled(const std::filesystem::path& folder, bool enabled)
{
    const auto found = std::ranges::find_if(
        switched_off_, [&](const std::filesystem::path& off) { return same_folder(off, folder); });
    if (enabled && found != switched_off_.end()) {
        switched_off_.erase(found);
    } else if (!enabled && found == switched_off_.end()) {
        switched_off_.push_back(normal(folder));
    }
}

bool PluginSettings::add_folder(const std::filesystem::path& folder,
                                std::span<const engine::ScanFolder> standard)
{
    if (folder.empty() || engine::utf8(folder).find_first_of("\r\n") != std::string::npos) {
        return false;
    }
    const auto is_it = [&](const auto& listed) { return same_folder(listed.path, folder); };
    if (std::ranges::any_of(added_, is_it) || std::ranges::any_of(standard, is_it)) {
        return false;
    }
    added_.push_back({normal(folder), true});
    return true;
}

bool PluginSettings::remove_folder(const std::filesystem::path& folder)
{
    const auto found = std::ranges::find_if(
        added_, [&](const engine::ScanFolder& listed) { return same_folder(listed.path, folder); });
    if (found == added_.end()) {
        return false;
    }
    added_.erase(found);
    return true;
}

bool PluginSettings::set_added_enabled(const std::filesystem::path& folder, bool enabled)
{
    const auto found = std::ranges::find_if(
        added_, [&](const engine::ScanFolder& listed) { return same_folder(listed.path, folder); });
    if (found == added_.end()) {
        return false;
    }
    found->enabled = enabled;
    return true;
}

bool PluginSettings::runs_alone(const engine::PluginKey& plugin) const
{
    return std::ranges::find(run_alone_, plugin) != run_alone_.end();
}

void PluginSettings::set_run_alone(const engine::PluginKey& plugin, bool alone)
{
    const auto found = std::ranges::find(run_alone_, plugin);
    if (alone && found == run_alone_.end()) {
        run_alone_.push_back(plugin);
    } else if (!alone && found != run_alone_.end()) {
        run_alone_.erase(found);
    }
}

std::filesystem::path plugin_settings_file(const std::filesystem::path& settings_folder)
{
    return settings_folder / "plugins.conf";
}

std::string to_text(const PluginSettings& settings)
{
    std::ostringstream out;
    out << settings_header(file_format);
    for (const std::filesystem::path& folder : settings.switched_off()) {
        out << "folder_off\t" << escape(engine::utf8(folder)) << '\n';
    }
    for (const engine::ScanFolder& folder : settings.added()) {
        out << "folder\t" << (folder.enabled ? "on" : "off") << '\t'
            << escape(engine::utf8(folder.path)) << '\n';
    }
    if (settings.sandbox_mode() != engine::SandboxMode::shared) {
        out << "sandbox_mode\t" << engine::sandbox_mode_word(settings.sandbox_mode()) << '\n';
    }
    for (const engine::PluginKey& plugin : settings.run_alone()) {
        out << "run_alone\t" << engine::plugin_format_word(plugin.format) << '\t'
            << escape(plugin.id) << '\n';
    }
    return out.str();
}

std::optional<PluginSettings> plugin_settings_from_text(std::string_view text, std::string* error)
{
    const auto fail = [error](std::string message) -> std::optional<PluginSettings> {
        return settings_error(error, std::move(message));
    };

    const auto lines = read_settings_lines(text, file_format, error);
    if (!lines) {
        return std::nullopt;
    }
    PluginSettings settings;
    for (const SettingsLine& fields : *lines) {
        const std::string_view key = fields[0];
        if (key == "folder_off") {
            if (fields.size() != 2 || fields[1].empty()) {
                return fail("a switched-off folder line needs a folder");
            }
            settings.set_standard_enabled(engine::path_from_utf8(unescape(fields[1])), false);
        } else if (key == "folder") {
            if (fields.size() != 3 || (fields[1] != "on" && fields[1] != "off")
                || fields[2].empty()) {
                return fail("a folder line needs \"on\" or \"off\" and a folder");
            }
            const auto folder = engine::path_from_utf8(unescape(fields[2]));
            // A repeat of a folder keeps the first.
            if (settings.add_folder(folder, {})) {
                settings.set_added_enabled(folder, fields[1] == "on");
            }
        } else if (key == "sandbox_mode") {
            // A word this version does not know leaves the mode as it was.
            if (fields.size() == 2) {
                if (const auto mode = engine::sandbox_mode_from_word(fields[1])) {
                    settings.set_sandbox_mode(*mode);
                }
            }
        } else if (key == "run_alone") {
            // A plugin of a format this version does not know, or with no id, is skipped.
            if (fields.size() == 3 && !fields[2].empty()) {
                if (const auto format = engine::plugin_format_from_word(fields[1])) {
                    settings.set_run_alone({*format, unescape(fields[2])}, true);
                }
            }
        }
        // Anything else is from a newer version: ignored.
    }
    return settings;
}

bool save_plugin_settings(const std::filesystem::path& file, const PluginSettings& settings,
                          std::string* error)
{
    return save_settings_text(file, to_text(settings), error);
}

std::optional<PluginSettings> load_plugin_settings(const std::filesystem::path& file,
                                                   std::string* error)
{
    const auto text = load_settings_text(file, error);
    return text ? plugin_settings_from_text(*text, error) : std::nullopt;
}

} // namespace evenflow::app
