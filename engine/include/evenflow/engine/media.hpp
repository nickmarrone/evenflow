// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>

namespace evenflow::engine {

// Copies a media file into the `media` folder of the Project folder
// `project_folder` (AUD-2, PRJ-1), creating it if needed, and returns the
// copy's path relative to the Project folder (PRJ-4), such as
// "media/loop.wav". The original is never changed, and nothing is written
// beside it.
//
// The same file imported twice is stored once: if `media` already holds a
// file of that name with the same bytes, that file is used. A different file
// with a name already taken is stored as "loop-2.wav", "loop-3.wav" and so on.
// (Recognising the same bytes under another name is #29.)
//
// The copy is written under a temporary name and then renamed, so `media`
// never holds part of a file. Throws std::filesystem::filesystem_error if the
// file cannot be read or copied. Does I/O: never call it on the audio thread.
[[nodiscard]] std::filesystem::path copy_into_project(const std::filesystem::path& file,
                                                      const std::filesystem::path& project_folder);

} // namespace evenflow::engine
