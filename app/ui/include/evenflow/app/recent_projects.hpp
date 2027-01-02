// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace evenflow::app {

// The Projects that were opened or saved last (PRJ-57), in a file of the user's settings. It is
// read anew each time, as another Evenflow may have written it. Nothing throws: a file that
// cannot be read or written is as though there were none.
class RecentProjects {
public:
    static constexpr std::size_t most = 10;

    explicit RecentProjects(const std::filesystem::path& settings_folder);

    struct Entry {
        std::filesystem::path folder;
        std::string text; // its name, and where it is if another has the same name
    };
    // The last one first. Whether they are still there is not looked at.
    [[nodiscard]] std::vector<Entry> all() const;
    void opened(const std::filesystem::path& folder) const;
    void forget(const std::filesystem::path& folder) const;
    void forget_all() const;

private:
    [[nodiscard]] std::vector<std::filesystem::path> folders() const;
    void keep(const std::vector<std::filesystem::path>& folders) const;

    std::filesystem::path file_;
};

} // namespace evenflow::app
