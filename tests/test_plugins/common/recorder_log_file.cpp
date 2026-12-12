// SPDX-License-Identifier: AGPL-3.0-or-later
#include "common/recorder_log.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cstdio>
#endif

namespace evenflow::test_plugins {

#ifdef _WIN32

// Opened with only the right to append, Windows writes each call at the end
// of the file in one step. Shared, so other instances and the test reading the
// log can open it too.
LogFile* open_log_file(const char* path)
{
    const HANDLE handle =
        CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return handle == INVALID_HANDLE_VALUE ? nullptr : static_cast<LogFile*>(handle);
}

void write_log_file(LogFile* file, const char* data, std::size_t size)
{
    DWORD written = 0;
    (void)WriteFile(static_cast<HANDLE>(file), data, static_cast<DWORD>(size), &written, nullptr);
}

void close_log_file(LogFile* file)
{
    (void)CloseHandle(static_cast<HANDLE>(file));
}

#else

// In append mode every write goes to the end in one step (O_APPEND); unbuffered,
// each line is one write.
LogFile* open_log_file(const char* path)
{
    std::FILE* file = std::fopen(path, "ab");
    if (file != nullptr) {
        std::setvbuf(file, nullptr, _IONBF, 0);
    }
    return reinterpret_cast<LogFile*>(file);
}

void write_log_file(LogFile* file, const char* data, std::size_t size)
{
    (void)std::fwrite(data, 1, size, reinterpret_cast<std::FILE*>(file));
}

void close_log_file(LogFile* file)
{
    (void)std::fclose(reinterpret_cast<std::FILE*>(file));
}

#endif

} // namespace evenflow::test_plugins
