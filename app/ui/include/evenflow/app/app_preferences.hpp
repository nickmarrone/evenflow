// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/stretch.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace evenflow::app {

// What the user chose about how the app behaves, kept in their settings folder
// between runs, beside the audio and plugin settings and never in a Project
// (PRJ-5).
struct AppPreferences {
    // The Stretch mode a clip is imported with (AUD-31): High quality unless
    // the user chose Repitch.
    engine::StretchMode default_stretch_mode = engine::StretchMode::high_quality;

    // Whether an imported file is referenced where it is rather than copied
    // into the Project folder (AUD-2, PRJ-4); copied unless the user chose
    // otherwise.
    bool reference_media_in_place = false;

    friend bool operator==(const AppPreferences&, const AppPreferences&) = default;
};

// The file the preferences are kept in, in the app's settings folder.
[[nodiscard]] std::filesystem::path app_preferences_file(
    const std::filesystem::path& settings_folder);

// The file's text, and the preferences it holds. Unknown lines are ignored, so
// a newer file still loads. Returns nullopt (and says why in *error, when
// given) if the text is not valid preferences.
[[nodiscard]] std::string to_text(const AppPreferences& preferences);
[[nodiscard]] std::optional<AppPreferences> app_preferences_from_text(std::string_view text,
                                                                      std::string* error = nullptr);

// Writes the file durably, creating the folder if needed. Returns false (and
// says why in *error) on failure; never throws.
bool save_app_preferences(const std::filesystem::path& file, const AppPreferences& preferences,
                          std::string* error = nullptr);
// Nullopt if the file is missing or invalid; *error says which, when given
// (empty for a missing file: that is not an error). Never throws.
[[nodiscard]] std::optional<AppPreferences> load_app_preferences(
    const std::filesystem::path& file, std::string* error = nullptr);

} // namespace evenflow::app
