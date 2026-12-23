// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Writing files so that a crash leaves the old version or the new one, never
// a mixture (PRJ-10).
//
// A file is written under a temporary name beside it, flushed to disk, then
// renamed over the old one, and the folder holding it flushed so the rename
// itself reaches the disk. The rename is the commit: before it the old file is
// whole, after it the new one is. A crash can leave the temporary behind; the
// next write of the same file replaces it.
//
// The platform differences live in flush_file(), flush_folder() and
// replace_file(). All of this does file I/O: call it on the UI thread or a
// background worker, never the audio thread.

#include <filesystem>
#include <functional>
#include <string_view>

namespace evenflow::engine {

// One step of a durable write, a save or a Save As. Each is reported after it
// has happened, so an observer sees what a crash at that point would leave.
enum class DurableStep
{
    folder_made,        // a missing folder was created
    media_linked,       // a media file was hard-linked into a new Project folder
    media_copied,       // a media file was copied into a new Project folder
    temporary_written,  // a file's new contents are whole under the temporary name
    file_flushed,       // a file's contents reached the disk
    replaced,           // the temporary was renamed over the file
    folder_flushed,     // a folder's list of names reached the disk
};

// Told of each step and the file or folder it concerns, in order. Tests use it
// to look at the disk between steps; an empty observer is never called.
using DurableObserver = std::function<void(DurableStep, const std::filesystem::path&)>;

// Tells `observer`, if there is one.
inline void notify(const DurableObserver& observer, DurableStep step,
                   const std::filesystem::path& path)
{
    if (observer) {
        observer(step, path);
    }
}

// The name a file is written under before it replaces `file`: a hidden name
// beside it in the same folder.
[[nodiscard]] std::filesystem::path temporary_name_for(const std::filesystem::path& file);

// Makes sure the file's contents are on the disk, not only in the operating
// system's cache. Throws std::filesystem::filesystem_error if it cannot.
void flush_file(const std::filesystem::path& file);

// Makes sure the folder's list of names (files made, renamed or removed in it)
// is on the disk. Does nothing where the file system cannot flush a folder,
// or on Windows, where replace_file() writes through instead.
void flush_folder(const std::filesystem::path& folder);

// Renames `from` over `to` in one step, replacing `to` if it exists. Both must
// be in the same folder (or at least on the same file system). On Windows it waits,
// for up to a second, while something else has `to` open.
void replace_file(const std::filesystem::path& from, const std::filesystem::path& to);

// Makes `folder` and any missing folders above it, flushing the folder above
// each one made so it is on the disk too.
void make_folders_durably(const std::filesystem::path& folder,
                          const DurableObserver& observer = {});

// Writes `bytes` to `file` so that a crash leaves either its old contents or
// `bytes` (see above). Throws std::filesystem::filesystem_error if it cannot;
// the old file is then unchanged and no temporary is left.
void write_file_durably(const std::filesystem::path& file, std::string_view bytes,
                        const DurableObserver& observer = {});

// Copies `from` to `to` the same way: through a temporary beside `to`, flushed
// before it is renamed into place.
void copy_file_durably(const std::filesystem::path& from, const std::filesystem::path& to,
                       const DurableObserver& observer = {});

} // namespace evenflow::engine
