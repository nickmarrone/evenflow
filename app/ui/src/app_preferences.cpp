// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/app_preferences.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include <charconv>
#include <exception>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>

namespace evenflow::app {

namespace {

constexpr std::string_view file_header = "evenflow-preferences";
constexpr int file_version = 1;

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

std::filesystem::path app_preferences_file(const std::filesystem::path& settings_folder)
{
    return settings_folder / "preferences.conf";
}

std::string to_text(const AppPreferences& preferences)
{
    std::ostringstream out;
    out << file_header << '\t' << file_version << '\n';
    out << "default_stretch_mode\t"
        << (preferences.default_stretch_mode == engine::StretchMode::high_quality ? "high_quality"
                                                                                  : "repitch")
        << '\n';
    out << "reference_media_in_place\t" << (preferences.reference_media_in_place ? "true" : "false")
        << '\n';
    return out.str();
}

std::optional<AppPreferences> app_preferences_from_text(std::string_view text, std::string* error)
{
    const auto fail = [error](std::string message) -> std::optional<AppPreferences> {
        if (error != nullptr) {
            *error = std::move(message);
        }
        return std::nullopt;
    };

    AppPreferences preferences;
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
                return fail("not an Evenflow preferences file");
            }
            int version = 0;
            const auto [end, code] =
                std::from_chars(fields[1].data(), fields[1].data() + fields[1].size(), version);
            if (code != std::errc{} || end != fields[1].data() + fields[1].size()) {
                return fail("not an Evenflow preferences file");
            }
            if (version != file_version) {
                return fail("preferences file version " + std::to_string(version)
                            + " is not supported");
            }
            header_seen = true;
            continue;
        }
        if (key == "default_stretch_mode") {
            if (fields.size() == 2 && fields[1] == "high_quality") {
                preferences.default_stretch_mode = engine::StretchMode::high_quality;
            } else if (fields.size() == 2 && fields[1] == "repitch") {
                preferences.default_stretch_mode = engine::StretchMode::repitch;
            } else {
                return fail("default_stretch_mode must be \"high_quality\" or \"repitch\"");
            }
        }
        if (key == "reference_media_in_place") {
            if (fields.size() == 2 && (fields[1] == "true" || fields[1] == "false")) {
                preferences.reference_media_in_place = fields[1] == "true";
            } else {
                return fail("reference_media_in_place must be \"true\" or \"false\"");
            }
        }
        // Anything else is from a newer version: ignored.
    }
    if (!header_seen) {
        return fail("not an Evenflow preferences file");
    }
    return preferences;
}

bool save_app_preferences(const std::filesystem::path& file, const AppPreferences& preferences,
                          std::string* error)
{
    try {
        if (file.has_parent_path()) {
            std::filesystem::create_directories(file.parent_path());
        }
        engine::write_file_durably(file, to_text(preferences));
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

std::optional<AppPreferences> load_app_preferences(const std::filesystem::path& file,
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
            *error = "cannot read " + engine::utf8(file);
        }
        return std::nullopt;
    }
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return app_preferences_from_text(text, error);
}

} // namespace evenflow::app
