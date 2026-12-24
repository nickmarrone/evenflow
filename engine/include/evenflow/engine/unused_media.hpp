// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The files in a Project's `media` folder that nothing uses (PRJ-51).

#include <evenflow/engine/project.hpp>

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace evenflow::engine {

struct UnusedMedia {
    std::filesystem::path stored{}; // relative to the Project folder
    std::uintmax_t bytes = 0;

    friend bool operator==(const UnusedMedia&, const UnusedMedia&) = default;
};

// What uses the files of one Project folder. Names count as the same in capitals and small
// letters, as some disks have it: rather one file too few is offered than one too many.
class MediaInUse {
public:
    explicit MediaInUse(std::filesystem::path project_folder);

    // As a clip names it: relative to the Project folder, or anywhere.
    void add(const std::filesystem::path& file);
    void add(const Project& project);
    void add(const ProjectSnapshot& snapshot);
    // The documents on the disk: the saved one, the recovery copy, and what lies beside them.
    // Throws std::runtime_error, with a message for the user, if one cannot be read: then
    // nobody knows what it needs.
    void add_documents();

    [[nodiscard]] bool has(const std::filesystem::path& file) const;
    // By name. Throws std::filesystem::filesystem_error.
    [[nodiscard]] std::vector<UnusedMedia> unused() const;

private:
    [[nodiscard]] std::string key(const std::filesystem::path& file) const;

    std::filesystem::path folder_;
    std::set<std::string> files_;
};

} // namespace evenflow::engine
