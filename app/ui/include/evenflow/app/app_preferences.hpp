// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/stretch.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace evenflow::app {

// How often the user can have a Project autosaved (PRJ-20, UI-10).
inline constexpr std::array<std::chrono::seconds, 6> autosave_interval_choices{
    std::chrono::seconds{15},  std::chrono::seconds{30},  engine::autosave_interval,
    std::chrono::seconds{120}, std::chrono::seconds{300}, std::chrono::seconds{600}};

// How long a sound file is at most, in seconds, that is held in memory whole (DSK-1): longer
// ones are played from the disk, or none with 0.
inline constexpr std::array<int, 6> from_disk_choices{10, 30, 60, 300, 600, 0};

// How far back Keep what was played can reach, in minutes (REC-38).
inline constexpr std::array<int, 8> kept_minutes_choices{0, 1, 2, 5, 10, 15, 20, 30};

// What the user chose about how the app behaves, kept in their settings folder
// between runs, beside the audio and plugin settings and never in a Project
// (PRJ-5).
struct AppPreferences {
    // The Stretch mode a clip is imported with (AUD-31): Smooth unless
    // the user chose Tape.
    engine::StretchMode default_stretch_mode = engine::StretchMode::high_quality;

    // Whether an imported file is referenced where it is rather than copied
    // into the Project folder (AUD-2, PRJ-4); copied unless the user chose
    // otherwise.
    bool reference_media_in_place = false;

    // Whether an imported MIDI file whose notes are on several channels is read as MPE (MPE-9).
    bool midi_files_as_mpe = false;

    // How often a Project with unsaved changes is autosaved (PRJ-20): one of
    // autosave_interval_choices.
    std::chrono::seconds autosave_interval = engine::autosave_interval;

    // The global launch quantization a new Project starts with (TR-10).
    engine::LaunchQuantization default_launch_quantization{};

    // Whether launching the selected Scene selects the one below it (GRID-43).
    bool select_next_scene = false;

    // How many minutes of what comes in on armed tracks are remembered (REC-38): one of
    // kept_minutes_choices.
    int kept_minutes = 5;

    // Sound files longer than this are played from the disk: one of from_disk_choices.
    int from_disk_if_longer_than = 60;

    // Whether clips of the Timeline take the automation of their track along (TED-17).
    bool automation_follows_clips = true;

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
