// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/unsaved_projects.hpp>

#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/recording_list.hpp>

#include <algorithm>
#include <string>
#include <system_error>
#include <utility>

namespace evenflow::app {

namespace fs = std::filesystem;

fs::path UnsavedProjects::make(const Claim& claim) const
{
    fs::create_directories(root_);
    for (int number = 1;; ++number) {
        fs::path folder = root_ / ("Project " + std::to_string(number));
        if (!fs::exists(folder) && claim(folder) && fs::create_directory(folder)) {
            return folder;
        }
    }
}

std::vector<fs::path> UnsavedProjects::left_over(const Claim& free) const
{
    std::vector<std::pair<fs::file_time_type, fs::path>> found;
    std::vector<fs::path> empty;
    std::error_code trouble;
    for (fs::directory_iterator each(root_, trouble), end; !trouble && each != end;
         each.increment(trouble)) {
        std::error_code ignored;
        if (!each->is_directory(ignored) || !free(each->path())) {
            continue;
        }
        const auto when =
            fs::last_write_time(engine::autosave_document_path(each->path()), ignored);
        if (!ignored) {
            found.emplace_back(when, each->path());
        } else if (!fs::exists(engine::recording_list_path(each->path()), ignored)) {
            empty.push_back(each->path());
        }
    }
    for (const fs::path& folder : empty) {
        std::error_code ignored;
        fs::remove_all(folder, ignored);
    }
    std::ranges::sort(found, std::ranges::greater{}, [](const auto& one) { return one.first; });
    std::vector<fs::path> folders;
    for (auto& [when, folder] : found) {
        folders.push_back(std::move(folder));
    }
    return folders;
}

} // namespace evenflow::app
