// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/app_preferences.hpp>

#include "settings_text.hpp"

#include <sstream>

namespace evenflow::app {

namespace {

constexpr SettingsFormat file_format{"evenflow-preferences", 1, "preferences"};

} // namespace

std::filesystem::path app_preferences_file(const std::filesystem::path& settings_folder)
{
    return settings_folder / "preferences.conf";
}

std::string to_text(const AppPreferences& preferences)
{
    std::ostringstream out;
    out << settings_header(file_format);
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
    const auto lines = read_settings_lines(text, file_format, error);
    if (!lines) {
        return std::nullopt;
    }
    AppPreferences preferences;
    for (const SettingsLine& fields : *lines) {
        const std::string_view key = fields[0];
        // A word this version does not know leaves the setting as it was, so
        // one line from a newer version does not lose the others.
        const std::string_view word = fields.size() == 2 ? fields[1] : std::string_view();
        if (key == "default_stretch_mode") {
            if (word == "high_quality") {
                preferences.default_stretch_mode = engine::StretchMode::high_quality;
            } else if (word == "repitch") {
                preferences.default_stretch_mode = engine::StretchMode::repitch;
            }
        } else if (key == "reference_media_in_place") {
            if (word == "true" || word == "false") {
                preferences.reference_media_in_place = word == "true";
            }
        }
        // Anything else is from a newer version: ignored.
    }
    return preferences;
}

bool save_app_preferences(const std::filesystem::path& file, const AppPreferences& preferences,
                          std::string* error)
{
    return save_settings_text(file, to_text(preferences), error);
}

std::optional<AppPreferences> load_app_preferences(const std::filesystem::path& file,
                                                   std::string* error)
{
    const auto text = load_settings_text(file, error);
    return text ? app_preferences_from_text(*text, error) : std::nullopt;
}

} // namespace evenflow::app
