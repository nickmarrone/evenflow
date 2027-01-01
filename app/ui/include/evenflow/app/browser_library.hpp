// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/browser_marks.hpp>
#include <evenflow/app/plugin_preset_service.hpp>
#include <evenflow/app/sound_index.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace evenflow::app {

// What the browser has whatever Project is open: the folders that the user added, what is in
// them, the tags and favourites, and the presets that plugins keep themselves. In the folder
// `Browser` of the app's settings. UI thread only.
class BrowserLibrary {
public:
    explicit BrowserLibrary(const std::filesystem::path& settings_folder);

    [[nodiscard]] const std::vector<std::filesystem::path>& folders() const noexcept
    {
        return folders_;
    }
    // Each saves, and returns why it could not, or nothing.
    std::string add_folder(const std::filesystem::path& folder);
    std::string remove_folder(const std::filesystem::path& folder);

    [[nodiscard]] const SoundIndex& sounds() const noexcept { return sounds_; }
    [[nodiscard]] BrowserMarks& marks() noexcept { return marks_; }

    // Asks the plugins for the presets they keep themselves, in the background (BRW-9).
    void find_presets(PluginPresetService::Setup setup) { presets_service_.start(std::move(setup)); }
    [[nodiscard]] bool finding_presets() const noexcept { return presets_service_.busy(); }
    [[nodiscard]] const std::vector<engine::PluginPreset>& plugin_presets() const noexcept
    {
        return presets_.presets;
    }
    // Those that crashed or hung as they were asked, in words for the user.
    [[nodiscard]] std::vector<std::string> preset_problems() const;
    [[nodiscard]] std::uint64_t presets_version() const noexcept { return presets_version_; }

    // Call regularly. True once each time the plugins have told of their presets.
    bool poll();
    // Something may have changed in the folders: the browser was opened.
    void look_again() { sounds_.look_again(); }

private:
    std::string set_folders(std::vector<std::filesystem::path> folders);

    std::filesystem::path file_;
    std::vector<std::filesystem::path> folders_;
    SoundIndex sounds_;
    BrowserMarks marks_;
    PluginPresetService presets_service_;
    PluginPresetService::Result presets_;
    std::uint64_t presets_version_ = 0;
};

} // namespace evenflow::app
