// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/media_search.hpp>

#include <evenflow/engine/media.hpp>
#include <evenflow/engine/path_text.hpp>


#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <system_error>
#include <utility>

namespace evenflow::engine {
namespace {

namespace fs = std::filesystem;

// The name as UTF-8, with A to Z folded to lower case.
std::string folded_name(const fs::path& path)
{
    std::string name = utf8(path.filename());
    for (char& letter : name) {
        if (letter >= 'A' && letter <= 'Z') {
            letter = static_cast<char>(letter - 'A' + 'a');
        }
    }
    return name;
}

bool stopped(const std::atomic<bool>* cancel)
{
    return cancel != nullptr && cancel->load(std::memory_order_relaxed);
}

struct Pending {
    fs::path folder;
    std::size_t depth = 0;
};

} // namespace

bool same_media_name(const fs::path& a, const fs::path& b)
{
    return folded_name(a) == folded_name(b);
}

MediaSearchResult search_media(std::span<const fs::path> folders, std::span<const fs::path> wanted,
                               const std::atomic<bool>* cancel, const MediaSearchLimits& limits)
{
    MediaSearchResult result;
    result.matches.resize(wanted.size());
    std::vector<std::string> names;
    names.reserve(wanted.size());
    for (const fs::path& file : wanted) {
        names.push_back(folded_name(file));
    }
    std::vector<std::vector<fs::path>> found(wanted.size());

    // Folders read, by where they really are, so that no folder is read twice
    // whatever reaches it (the same folder chosen twice, one inside another, a
    // Windows junction that leads back up).
    std::set<fs::path> read;
    std::vector<Pending> pending;
    for (auto it = folders.rbegin(); it != folders.rend(); ++it) {
        pending.push_back({*it, 0});
    }

    while (!pending.empty()) {
        if (stopped(cancel)) {
            result.cancelled = true;
            break;
        }
        Pending current = std::move(pending.back());
        pending.pop_back();
        std::error_code error;
        // A folder the user chose may itself be a link: resolved here.
        const fs::path real = fs::canonical(current.folder, error);
        if (error || !read.insert(real).second) {
            ++result.folders_skipped;
            continue;
        }
        if (result.folders_searched >= limits.max_folders) {
            result.truncated = true;
            break;
        }
        fs::directory_iterator entries(real, fs::directory_options::none, error);
        if (error) {
            ++result.folders_skipped;
            continue;
        }
        ++result.folders_searched;
        std::vector<fs::path> below;
        for (; entries != fs::directory_iterator(); entries.increment(error)) {
            if (error) {
                ++result.folders_skipped; // the rest of this folder cannot be read
                break;
            }
            if (stopped(cancel)) {
                result.cancelled = true;
                break;
            }
            const fs::directory_entry& entry = *entries;
            std::error_code status_error;
            const fs::file_status own = entry.symlink_status(status_error);
            if (status_error) {
                continue;
            }
            if (own.type() == fs::file_type::directory) {
                if (current.depth >= limits.max_depth) {
                    ++result.folders_skipped;
                    result.truncated = true;
                } else {
                    below.push_back(entry.path());
                }
                continue;
            }
            if (own.type() == fs::file_type::symlink) {
                // A link to a file is a file; a link to a folder is not followed.
                const fs::file_status target = entry.status(status_error);
                if (!status_error && target.type() == fs::file_type::directory) {
                    ++result.folders_skipped;
                    continue;
                }
                if (status_error || target.type() != fs::file_type::regular) {
                    continue;
                }
            } else if (own.type() != fs::file_type::regular) {
                continue;
            }
            const std::string name = folded_name(entry.path());
            for (std::size_t n = 0; n < wanted.size(); ++n) {
                if (name == names[n]) {
                    if (found[n].size() >= limits.max_matches) {
                        result.truncated = true;
                    } else {
                        found[n].push_back(entry.path());
                    }
                }
            }
        }
        if (result.cancelled) {
            break;
        }
        // Read the folders just found next, in order: the stack is last in
        // first out, so push them backwards.
        std::ranges::sort(below);
        for (auto it = below.rbegin(); it != below.rend(); ++it) {
            pending.push_back({*it, current.depth + 1});
        }
    }

    // One path for each file: sorted, a file reached twice or held twice (the
    // same bytes) counted once, the first path in order kept.
    for (std::size_t n = 0; n < wanted.size(); ++n) {
        std::ranges::sort(found[n]);
        for (const fs::path& candidate : found[n]) {
            bool again = false;
            for (const fs::path& kept : result.matches[n]) {
                try {
                    again = files_have_same_bytes(kept, candidate, cancel);
                } catch (const fs::filesystem_error&) {
                    // One that cannot be read is a different file: the user
                    // sees both, and the one that cannot be read is refused
                    // when chosen.
                    again = false;
                }
                if (again) {
                    break;
                }
            }
            if (!again) {
                result.matches[n].push_back(candidate);
            }
        }
    }
    // Stopped while comparing: identical files may be listed apart.
    result.cancelled = result.cancelled || stopped(cancel);
    return result;
}

} // namespace evenflow::engine
