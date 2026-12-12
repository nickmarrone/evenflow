// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Looking for media that went missing, in folders the user chooses (AUD-50).
//
// The search is a pure function of the disk: it changes nothing, and it takes
// no lock, so a thread of its own can run it while the window goes on. It is
// bounded (a depth, a number of folders and of matches) and can be cancelled.

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

// How a file's name is compared with the name of the file that is missing
// (AUD-50): the same name once the letters A to Z are folded to lower case, so
// that a Project finds "Loop.WAV" for "loop.wav" the same way on Linux (where
// names tell cases apart) as on Windows and macOS (where they usually do
// not). Other characters are compared as they are: no Unicode normalization
// or folding is done, so a name that differs only in the form of an accent is
// not the same name.
[[nodiscard]] bool same_media_name(const std::filesystem::path& a, const std::filesystem::path& b);

struct MediaSearchLimits {
    // Folders below a chosen folder that are entered.
    std::size_t max_depth = 32;
    // Folders read in all, the chosen ones included.
    std::size_t max_folders = 200'000;
    // Files that bear a wanted name, kept for each of them before identical
    // ones are folded; more are not looked at.
    std::size_t max_matches = 64;
};

struct MediaSearchResult {
    // For each wanted file, in the order they were asked for: the files that
    // have its name (same_media_name()), sorted, with a file reached by two
    // paths, and files with identical bytes, folded into the first. One entry
    // means the file is found; none that it is not; several that the user has
    // to choose.
    std::vector<std::vector<std::filesystem::path>> matches;
    // Folders that were read.
    std::size_t folders_searched = 0;
    // Folders that were not: unreadable, linked to (a symbolic link to a
    // folder is not followed, so no loop of them can trap the search),
    // already read through another path, or deeper than the limit.
    std::size_t folders_skipped = 0;
    // The search was stopped by its cancel flag; `matches` holds what was found.
    bool cancelled = false;
    // A limit was reached, so there may be more than were found.
    bool truncated = false;
};

// Looks in each of `folders` and the folders below it for files that have the
// name of each of `wanted` (only the last part of each path is used). A folder
// that cannot be read is skipped, never an error. Stops promptly, with
// `cancelled` set, once `cancel` becomes true. Does I/O: never call it on the
// UI thread or the audio thread.
[[nodiscard]] MediaSearchResult search_media(std::span<const std::filesystem::path> folders,
                                             std::span<const std::filesystem::path> wanted,
                                             const std::atomic<bool>* cancel = nullptr,
                                             const MediaSearchLimits& limits = {});

} // namespace evenflow::engine
