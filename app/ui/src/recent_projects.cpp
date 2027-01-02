// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/recent_projects.hpp>

#include "settings_text.hpp"

#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <optional>

namespace evenflow::app {

namespace fs = std::filesystem;

namespace {

constexpr SettingsFormat file_format{"evenflow-recent-projects", 1, "recent Projects"};

} // namespace

RecentProjects::RecentProjects(const fs::path& settings_folder)
    : file_(settings_folder / "recent-projects.conf")
{
}

std::vector<fs::path> RecentProjects::folders() const
{
    std::vector<fs::path> found;
    const std::optional<std::string> text = load_settings_text(file_, nullptr);
    if (!text) {
        return found;
    }
    for (const SettingsLine& fields :
         read_settings_lines(*text, file_format, nullptr).value_or(std::vector<SettingsLine>{})) {
        if (fields.size() == 2 && fields[0] == "project" && found.size() < most) {
            found.push_back(engine::path_from_utf8(unescape(fields[1])));
        }
    }
    return found;
}

void RecentProjects::keep(const std::vector<fs::path>& folders) const
{
    std::string text = settings_header(file_format);
    for (const fs::path& folder : folders) {
        text += "project\t" + escape(engine::utf8(folder)) + "\n";
    }
    (void)save_settings_text(file_, text, nullptr);
}

std::vector<RecentProjects::Entry> RecentProjects::all() const
{
    const std::vector<fs::path> found = folders();
    std::vector<Entry> entries;
    for (const fs::path& folder : found) {
        std::string text = engine::utf8(folder.filename());
        if (std::ranges::count(found, folder.filename(), &fs::path::filename) > 1) {
            text += " (" + engine::utf8(folder.parent_path()) + ")";
        }
        entries.push_back({folder, std::move(text)});
    }
    return entries;
}

void RecentProjects::opened(const fs::path& folder) const
{
    std::vector<fs::path> now = folders();
    std::erase(now, folder);
    now.insert(now.begin(), folder);
    now.resize(std::min(now.size(), most));
    keep(now);
}

void RecentProjects::forget(const fs::path& folder) const
{
    std::vector<fs::path> now = folders();
    if (std::erase(now, folder) > 0) {
        keep(now);
    }
}

void RecentProjects::forget_all() const
{
    keep({});
}

} // namespace evenflow::app
