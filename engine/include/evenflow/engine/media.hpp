// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <filesystem>

namespace evenflow::engine {

// Where an imported file is kept (AUD-2): copied into the Project folder, the
// default, or referenced in place by its absolute path (PRJ-4).
enum class MediaStorage { copy, reference };

// Copies a media file into the `media` folder of the Project folder
// `project_folder` (AUD-2, PRJ-1), creating it if needed, and returns the
// copy's path relative to the Project folder (PRJ-4), such as
// "media/loop.wav". The original is never changed, and nothing is written
// beside it.
//
// The same file imported twice is stored once: if `media` already holds a
// file with the same bytes, under any name, that file is used. A different
// file with a name already taken is stored as "loop-2.wav", "loop-3.wav" and
// so on.
//
// The copy is written under a temporary name and then renamed, so `media`
// never holds part of a file. Throws std::filesystem::filesystem_error if the
// file cannot be read or copied. Does I/O: never call it on the audio thread.
[[nodiscard]] std::filesystem::path copy_into_project(const std::filesystem::path& file,
                                                      const std::filesystem::path& project_folder);

// The reference to store for a file kept where it is (AUD-2, PRJ-4): its
// absolute path. Nothing is copied or written. Throws
// std::filesystem::filesystem_error if it is not a file that exists.
[[nodiscard]] std::filesystem::path reference_in_place(const std::filesystem::path& file);

// Whether two files hold the same bytes, or are one file (the same path, or
// two names for it); false at once if their sizes differ. Throws
// std::filesystem::filesystem_error if either cannot be read. Returns false
// promptly, without an answer, once `cancel` becomes true. Does I/O.
[[nodiscard]] bool files_have_same_bytes(const std::filesystem::path& a,
                                         const std::filesystem::path& b,
                                         const std::atomic<bool>* cancel = nullptr);

} // namespace evenflow::engine
