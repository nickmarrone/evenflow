// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_settings.hpp>

#include <evenflow/engine/durable_file.hpp>

#include <algorithm>
#include <charconv>
#include <system_error>
#include <exception>
#include <fstream>
#include <iterator>
#include <sstream>
#include <utility>

namespace evenflow::app {

namespace {

constexpr std::string_view file_header = "evenflow-plugin-settings";
constexpr int file_version = 1;

std::filesystem::path normal(const std::filesystem::path& folder)
{
    std::filesystem::path result = folder.lexically_normal();
    if (!result.has_filename() && result.has_parent_path()) {
        result = result.parent_path(); // "/a/b/" is "/a/b"
    }
    return result;
}

std::string text_of(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::filesystem::path path_of(std::string_view text)
{
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

std::string escape(std::string_view text)
{
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '\t': out += "\\t"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string unescape(std::string_view text)
{
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            ++i;
            switch (text[i]) {
            case 't': out += '\t'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            default: out += text[i]; break;
            }
        } else {
            out += text[i];
        }
    }
    return out;
}

std::vector<std::string_view> split(std::string_view text, char separator)
{
    std::vector<std::string_view> parts;
    while (true) {
        const auto at = text.find(separator);
        if (at == std::string_view::npos) {
            parts.push_back(text);
            return parts;
        }
        parts.push_back(text.substr(0, at));
        text.remove_prefix(at + 1);
    }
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
    if (folder.empty() || text_of(folder).find_first_of("\r\n") != std::string::npos) {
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
    out << file_header << '\t' << file_version << '\n';
    for (const std::filesystem::path& folder : settings.switched_off()) {
        out << "folder_off\t" << escape(text_of(folder)) << '\n';
    }
    for (const engine::ScanFolder& folder : settings.added()) {
        out << "folder\t" << (folder.enabled ? "on" : "off") << '\t'
            << escape(text_of(folder.path)) << '\n';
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
        if (error != nullptr) {
            *error = std::move(message);
        }
        return std::nullopt;
    };

    PluginSettings settings;
    bool header_seen = false;
    for (auto line : split(text, '\n')) {
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line.empty()) {
            continue;
        }
        const auto fields = split(line, '\t');
        const std::string_view key = fields[0];
        if (!header_seen) {
            if (key != file_header || fields.size() != 2) {
                return fail("not an Evenflow plugin settings file");
            }
            int version = 0;
            const auto [end, code] =
                std::from_chars(fields[1].data(), fields[1].data() + fields[1].size(), version);
            if (code != std::errc{} || end != fields[1].data() + fields[1].size()) {
                return fail("not an Evenflow plugin settings file");
            }
            if (version != file_version) {
                return fail("plugin settings file version " + std::to_string(version)
                            + " is not supported");
            }
            header_seen = true;
            continue;
        }
        if (key == "folder_off") {
            if (fields.size() != 2 || fields[1].empty()) {
                return fail("a switched-off folder line needs a folder");
            }
            settings.set_standard_enabled(path_of(unescape(fields[1])), false);
        } else if (key == "folder") {
            if (fields.size() != 3 || (fields[1] != "on" && fields[1] != "off")
                || fields[2].empty()) {
                return fail("a folder line needs \"on\" or \"off\" and a folder");
            }
            const auto folder = path_of(unescape(fields[2]));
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
    if (!header_seen) {
        return fail("not an Evenflow plugin settings file");
    }
    return settings;
}

bool save_plugin_settings(const std::filesystem::path& file, const PluginSettings& settings,
                          std::string* error)
{
    try {
        if (file.has_parent_path()) {
            std::filesystem::create_directories(file.parent_path());
        }
        engine::write_file_durably(file, to_text(settings));
    } catch (const std::exception& problem) {
        if (error != nullptr) {
            *error = problem.what();
        }
        return false;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

std::optional<PluginSettings> load_plugin_settings(const std::filesystem::path& file,
                                                   std::string* error)
{
    if (error != nullptr) {
        error->clear();
    }
    std::error_code code;
    if (!std::filesystem::exists(file, code)) {
        return std::nullopt;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        if (error != nullptr) {
            *error = "cannot read " + text_of(file);
        }
        return std::nullopt;
    }
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return plugin_settings_from_text(text, error);
}

} // namespace evenflow::app
