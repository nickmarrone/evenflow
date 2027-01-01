// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/app_preferences.hpp>

#include "settings_text.hpp"

#include <evenflow/app/grid_model.hpp>

#include <algorithm>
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
        << engine::word_for(preferences.default_stretch_mode, engine::stretch_mode_words)
        << '\n';
    out << "reference_media_in_place\t" << (preferences.reference_media_in_place ? "true" : "false")
        << '\n';
    out << "midi_files_as_mpe\t" << (preferences.midi_files_as_mpe ? "true" : "false") << '\n';
    out << "autosave_seconds\t" << preferences.autosave_interval.count() << '\n';
    out << "default_launch_quantization\t"
        << launch_quantization_name(preferences.default_launch_quantization) << '\n';
    out << "automation_follows_clips\t"
        << (preferences.automation_follows_clips ? "true" : "false") << '\n';
    out << "select_next_scene\t" << (preferences.select_next_scene ? "true" : "false") << '\n';
    out << "kept_minutes\t" << preferences.kept_minutes << '\n';
    out << "from_disk_if_longer_than\t" << preferences.from_disk_if_longer_than << '\n';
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
            preferences.default_stretch_mode = engine::value_for(word, engine::stretch_mode_words)
                                                   .value_or(preferences.default_stretch_mode);
        } else if (key == "reference_media_in_place") {
            if (word == "true" || word == "false") {
                preferences.reference_media_in_place = word == "true";
            }
        } else if (key == "midi_files_as_mpe") {
            if (word == "true" || word == "false") {
                preferences.midi_files_as_mpe = word == "true";
            }
        } else if (key == "select_next_scene") {
            if (word == "true" || word == "false") {
                preferences.select_next_scene = word == "true";
            }
        } else if (key == "automation_follows_clips") {
            if (word == "true" || word == "false") {
                preferences.automation_follows_clips = word == "true";
            }
        } else if (key == "autosave_seconds") {
            const auto chosen = std::ranges::find(
                autosave_interval_choices, word,
                [](std::chrono::seconds interval) { return std::to_string(interval.count()); });
            if (chosen != autosave_interval_choices.end()) {
                preferences.autosave_interval = *chosen;
            }
        } else if (key == "kept_minutes") {
            const auto chosen =
                std::ranges::find(kept_minutes_choices, word,
                                  [](int minutes) { return std::to_string(minutes); });
            if (chosen != kept_minutes_choices.end()) {
                preferences.kept_minutes = *chosen;
            }
        } else if (key == "from_disk_if_longer_than") {
            const auto chosen = std::ranges::find(
                from_disk_choices, word, [](int seconds) { return std::to_string(seconds); });
            if (chosen != from_disk_choices.end()) {
                preferences.from_disk_if_longer_than = *chosen;
            }
        } else if (key == "default_launch_quantization") {
            const auto choices = launch_quantization_choices();
            const auto chosen = std::ranges::find(choices, word, launch_quantization_name);
            if (chosen != choices.end()) {
                preferences.default_launch_quantization = *chosen;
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
