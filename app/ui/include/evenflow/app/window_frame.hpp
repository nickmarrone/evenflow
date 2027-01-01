// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace evenflow::app {

// Where the areas of the main window stand (UI-50), and what gives way as it gets
// smaller (UI-53). In points.
inline constexpr int frame_least_width = 1280;
inline constexpr int frame_least_height = 720;
inline constexpr int frame_transport_height = 52;
inline constexpr int frame_status_height = 30;
inline constexpr int frame_left_open = 244;
inline constexpr int frame_left_least = 236; // of the browser, which can be made wider (UI-165)
inline constexpr int frame_left_most = 480;
inline constexpr int frame_left_folded = 40;
inline constexpr int frame_left_folded_with_jacks = 64; // in Patch view (UI-94)
inline constexpr int frame_left_folds_below = 1600; // the window's width
inline constexpr int frame_grid_wanted = 330;       // the heads and ten Scenes
inline constexpr int frame_grid_least = 180;
// In Perform the folded panel has room for the voltages of the CV outputs (UI-102), and the
// Grid wants its large heads and eight Scenes (UI-100).
inline constexpr int frame_left_folded_in_perform = 76;
inline constexpr int frame_grid_wanted_in_perform = 476;

enum class WindowLayout { perform, build }; // UI-51

struct FrameArea {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    [[nodiscard]] int right() const { return x + width; }
    [[nodiscard]] int bottom() const { return y + height; }
    friend bool operator==(const FrameArea&, const FrameArea&) = default;
};

// What the user chose, remembered on the computer (UI-55).
struct FrameChoices {
    WindowLayout layout = WindowLayout::build;
    bool timeline = false; // shown in place of the Grid (UI-120)
    std::optional<bool> left_open = std::nullopt;   // none: by the window's width
    bool browser = false; // in the left panel, in place of CV (BRW-1)
    bool browser_in_perform = false; // where it is closed unless it is opened there (UI-165)
    std::optional<int> browser_width = std::nullopt; // none: as wide as CV
    std::optional<int> lower_height = std::nullopt; // none: as tall as it wants to be
    std::optional<int> lower_height_in_perform = std::nullopt; // which has its own
    bool lower_fills = false;
    bool strips_whole = false; // their rows come before the height of what is around them
    bool patch_view = false;
    bool all_cables = false; // those of every Source, not only of the selected one
    int cable_opacity = 60;  // in percent
    std::set<std::string> hidden_rows{"crossfader", "delays"}; // of the strips
    // That of the layout.
    [[nodiscard]] std::optional<int>& own_lower_height()
    {
        return layout == WindowLayout::perform ? lower_height_in_perform : lower_height;
    }
    [[nodiscard]] const std::optional<int>& own_lower_height() const
    {
        return layout == WindowLayout::perform ? lower_height_in_perform : lower_height;
    }
    friend bool operator==(const FrameChoices&, const FrameChoices&) = default;
};

// The heights that what stands in the areas asks for.
struct FrameNeeds {
    int strips_least = 0; // level, Mute and Solo
    int strips_whole = 0; // with every row that is not hidden
    int lower_least = 0;
    int lower_wanted = 0;
};

struct Frame {
    FrameArea transport;
    FrameArea left;
    FrameArea grid;
    FrameArea strips;
    FrameArea lower;
    FrameArea status;
    bool left_open = false;
};

// The widest that the browser can be: the Grid keeps four tracks beside it (UI-165).
[[nodiscard]] int browser_most(int width);

[[nodiscard]] Frame frame_of(int width, int height, const FrameChoices& choices,
                             const FrameNeeds& needs);

// The file of the choices in the app's settings folder, and its text.
[[nodiscard]] std::filesystem::path frame_choices_file(const std::filesystem::path& settings_folder);
[[nodiscard]] std::string to_text(const FrameChoices& choices);
[[nodiscard]] std::optional<FrameChoices> frame_choices_from_text(std::string_view text,
                                                                  std::string* error = nullptr);

// The choices kept in the settings folder: as the window starts if there are none, or if
// they cannot be read. Saving says whether it could.
[[nodiscard]] FrameChoices load_frame_choices(const std::filesystem::path& settings_folder);
bool save_frame_choices(const std::filesystem::path& settings_folder, const FrameChoices& choices);

} // namespace evenflow::app
