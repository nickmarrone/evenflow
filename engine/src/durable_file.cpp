// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/durable_file.hpp>

#include <cerrno>
#include <cstdio>
#include <fstream>
#include <ios>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace evenflow::engine {

namespace fs = std::filesystem;

namespace {

void notify(const DurableObserver& observer, DurableStep step, const fs::path& path)
{
    if (observer) {
        observer(step, path);
    }
}

// The folder holding `path`: its parent, or the current folder for a bare name.
fs::path folder_of(const fs::path& path)
{
    fs::path folder = path.parent_path();
    return folder.empty() ? fs::path(".") : folder;
}

// Flushes the temporary, renames it over `file` and flushes the folder
// holding them. The temporary is removed if anything before the rename fails.
void commit(const fs::path& temporary, const fs::path& file, const DurableObserver& observer)
{
    try {
        notify(observer, DurableStep::temporary_written, temporary);
        flush_file(temporary);
        notify(observer, DurableStep::file_flushed, temporary);
        replace_file(temporary, file);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw;
    }
    notify(observer, DurableStep::replaced, file);
    const fs::path folder = folder_of(file);
    flush_folder(folder);
    notify(observer, DurableStep::folder_flushed, folder);
}

#ifdef _WIN32

std::error_code last_error()
{
    return {static_cast<int>(::GetLastError()), std::system_category()};
}

#else

std::error_code last_error()
{
    return {errno, std::generic_category()};
}

// Opens `path` and asks for everything written to it to reach the disk.
// Returns 0, or the errno of the step that failed.
int sync_path(const fs::path& path, int flags)
{
    int descriptor = -1;
    do {
        descriptor = ::open(path.c_str(), flags | O_CLOEXEC);
    } while (descriptor == -1 && errno == EINTR);
    if (descriptor == -1) {
        return errno;
    }
    int result = -1;
#ifdef __APPLE__
    // On macOS fsync() leaves the data in the drive's own cache; F_FULLFSYNC
    // asks the drive to write it. File systems without it get fsync().
    result = ::fcntl(descriptor, F_FULLFSYNC);
#endif
    if (result == -1) {
        do {
            result = ::fsync(descriptor);
        } while (result == -1 && errno == EINTR);
    }
    const int error = result == -1 ? errno : 0;
    ::close(descriptor);
    return error;
}

#endif

} // namespace

fs::path temporary_name_for(const fs::path& file)
{
    fs::path temporary = file.parent_path() / ".";
    temporary += file.filename();
    temporary += ".part";
    return temporary;
}

#ifdef _WIN32

void flush_file(const fs::path& file)
{
    const HANDLE handle =
        ::CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        throw fs::filesystem_error("could not open the file to flush it", file, last_error());
    }
    const BOOL flushed = ::FlushFileBuffers(handle);
    const std::error_code error = flushed ? std::error_code() : last_error();
    ::CloseHandle(handle);
    if (!flushed) {
        throw fs::filesystem_error("could not flush the file to disk", file, error);
    }
}

void flush_folder(const fs::path&)
{
    // Windows has no portable way to flush a folder's names; replace_file()
    // asks for the rename to be written through instead.
}

void replace_file(const fs::path& from, const fs::path& to)
{
    // Windows refuses while anything has the old file open: a plugin that loads in the
    // background reading its state, a virus scanner. They are done in a moment.
    constexpr int tries = 100;
    constexpr DWORD pause_ms = 10;
    for (int n = 1;; ++n) {
        if (::MoveFileExW(from.c_str(), to.c_str(),
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return;
        }
        const DWORD error = ::GetLastError();
        const bool in_use = error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED;
        if (!in_use || n == tries) {
            throw fs::filesystem_error(
                "could not rename the file", from, to,
                std::error_code(static_cast<int>(error), std::system_category()));
        }
        ::Sleep(pause_ms);
    }
}

#else

void flush_file(const fs::path& file)
{
    if (const int error = sync_path(file, O_RDONLY); error != 0) {
        throw fs::filesystem_error("could not flush the file to disk", file,
                                   std::error_code(error, std::generic_category()));
    }
}

void flush_folder(const fs::path& folder)
{
    const int error = sync_path(folder, O_RDONLY | O_DIRECTORY);
    // Some file systems cannot flush a folder; there is nothing more to do.
    if (error != 0 && error != EINVAL && error != ENOTSUP) {
        throw fs::filesystem_error("could not flush the folder to disk", folder,
                                   std::error_code(error, std::generic_category()));
    }
}

void replace_file(const fs::path& from, const fs::path& to)
{
    // rename() replaces `to` in one step (POSIX).
    if (::rename(from.c_str(), to.c_str()) != 0) {
        throw fs::filesystem_error("could not rename the file", from, to, last_error());
    }
}

#endif

void make_folders_durably(const fs::path& folder, const DurableObserver& observer)
{
    std::vector<fs::path> missing;
    for (fs::path at = folder.has_filename() ? folder : folder.parent_path();
         !at.empty() && !fs::exists(at); at = at.parent_path()) {
        missing.push_back(at);
        if (at == at.parent_path()) {
            break;
        }
    }
    for (auto at = missing.rbegin(); at != missing.rend(); ++at) {
        fs::create_directory(*at);
        notify(observer, DurableStep::folder_made, *at);
        const fs::path parent = folder_of(*at);
        flush_folder(parent);
        notify(observer, DurableStep::folder_flushed, parent);
    }
}

void write_file_durably(const fs::path& file, std::string_view bytes,
                        const DurableObserver& observer)
{
    const fs::path temporary = temporary_name_for(file);
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (!out) {
            std::error_code ignored;
            fs::remove(temporary, ignored);
            throw fs::filesystem_error("could not write the file", temporary,
                                       std::make_error_code(std::errc::io_error));
        }
    }
    commit(temporary, file, observer);
}

void copy_file_durably(const fs::path& from, const fs::path& to, const DurableObserver& observer)
{
    const fs::path temporary = temporary_name_for(to);
    try {
        fs::copy_file(from, temporary, fs::copy_options::overwrite_existing);
        // A copy of a read-only file is read-only too, and Windows cannot
        // flush a file it cannot open for writing.
        fs::permissions(temporary, fs::perms::owner_write, fs::perm_options::add);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw;
    }
    commit(temporary, to, observer);
}

} // namespace evenflow::engine
