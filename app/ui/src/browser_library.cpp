// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/browser_library.hpp>

#include "settings_text.hpp"

#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {
namespace {

constexpr SettingsFormat format{
    .header = "evenflow-browser", .version = 1, .name = "browser's folders"};

} // namespace

BrowserLibrary::BrowserLibrary(const std::filesystem::path& settings_folder)
    : file_(settings_folder / "Browser" / "folders.conf"),
      sounds_(settings_folder / "Browser" / "Cache"),
      marks_(settings_folder / "Browser" / "tags.conf")
{
    const auto text = load_settings_text(file_, nullptr);
    const auto lines = text ? read_settings_lines(*text, format, nullptr) : std::nullopt;
    if (lines) {
        for (const SettingsLine& line : *lines) {
            if (line.size() == 2 && line[0] == "folder") {
                folders_.push_back(engine::path_from_utf8(unescape(line[1])));
            }
        }
    }
    sounds_.set_folders(folders_);
}

std::string BrowserLibrary::add_folder(const std::filesystem::path& folder)
{
    if (std::ranges::count(folders_, folder) != 0) {
        return "The browser has this folder already.";
    }
    std::vector<std::filesystem::path> folders = folders_;
    folders.push_back(folder);
    return set_folders(std::move(folders));
}

std::string BrowserLibrary::remove_folder(const std::filesystem::path& folder)
{
    std::vector<std::filesystem::path> folders = folders_;
    std::erase(folders, folder);
    return set_folders(std::move(folders));
}

std::string BrowserLibrary::set_folders(std::vector<std::filesystem::path> folders)
{
    folders_ = std::move(folders);
    sounds_.set_folders(folders_);
    std::string text = settings_header(format);
    for (const std::filesystem::path& folder : folders_) {
        text += "folder\t" + escape(engine::utf8(folder)) + '\n';
    }
    std::string error;
    (void)save_settings_text(file_, text, &error);
    return error;
}

std::vector<std::string> BrowserLibrary::preset_problems() const
{
    std::vector<std::string> problems;
    for (const engine::ScanFailure& failure : presets_.failures) {
        problems.push_back("The presets of \"" + engine::utf8(failure.file.filename())
                           + "\" could not be read: " + failure.detail);
    }
    return problems;
}

bool BrowserLibrary::poll()
{
    sounds_.poll();
    auto result = presets_service_.take_result();
    if (!result) {
        return false;
    }
    presets_ = std::move(*result);
    ++presets_version_;
    return true;
}

} // namespace evenflow::app
