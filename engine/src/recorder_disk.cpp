// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/recorder_disk.hpp>

#include <algorithm>
#include <cerrno>
#include <limits>
#include <system_error>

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
#include <sys/types.h>
#include <unistd.h>
#endif

namespace evenflow::engine {

namespace {

#ifdef _WIN32

class NativeFile final : public RecorderFile {
public:
    explicit NativeFile(HANDLE handle) noexcept : handle_(handle) {}
    ~NativeFile() override { ::CloseHandle(handle_); }
    NativeFile(const NativeFile&) = delete;
    NativeFile& operator=(const NativeFile&) = delete;
    NativeFile(NativeFile&&) = delete;
    NativeFile& operator=(NativeFile&&) = delete;

    static std::unique_ptr<RecorderFile> create(const std::filesystem::path& file)
    {
        const HANDLE handle = ::CreateFileW(
            file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        return handle != INVALID_HANDLE_VALUE ? std::make_unique<NativeFile>(handle) : nullptr;
    }
    bool write(std::uint64_t at, std::span<const char> bytes) override
    {
        while (!bytes.empty()) {
            OVERLAPPED place{};
            place.Offset = static_cast<DWORD>(at & 0xFFFF'FFFFU);
            place.OffsetHigh = static_cast<DWORD>(at >> 32);
            const auto count =
                static_cast<DWORD>(std::min<std::size_t>(bytes.size(), std::size_t{1} << 30));
            DWORD done = 0;
            if (!::WriteFile(handle_, bytes.data(), count, &done, &place) || done == 0) {
                return false;
            }
            at += done;
            bytes = bytes.subspan(done);
        }
        return true;
    }
    bool flush() override { return ::FlushFileBuffers(handle_) != 0; }

private:
    HANDLE handle_;
};

#else

class NativeFile final : public RecorderFile {
public:
    explicit NativeFile(int descriptor) noexcept : descriptor_(descriptor) {}
    ~NativeFile() override { ::close(descriptor_); }
    NativeFile(const NativeFile&) = delete;
    NativeFile& operator=(const NativeFile&) = delete;
    NativeFile(NativeFile&&) = delete;
    NativeFile& operator=(NativeFile&&) = delete;

    static std::unique_ptr<RecorderFile> create(const std::filesystem::path& file)
    {
        int descriptor = -1;
        do {
            descriptor = ::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        } while (descriptor == -1 && errno == EINTR);
        return descriptor != -1 ? std::make_unique<NativeFile>(descriptor) : nullptr;
    }
    bool write(std::uint64_t at, std::span<const char> bytes) override
    {
        while (!bytes.empty()) {
            const ssize_t done =
                ::pwrite(descriptor_, bytes.data(), bytes.size(), static_cast<off_t>(at));
            if (done < 0 && errno == EINTR) {
                continue;
            }
            if (done <= 0) {
                return false;
            }
            at += static_cast<std::uint64_t>(done);
            bytes = bytes.subspan(static_cast<std::size_t>(done));
        }
        return true;
    }
    bool flush() override
    {
#ifdef __APPLE__
        // As flush_file() does: fsync() alone leaves it in the drive's own cache.
        if (::fcntl(descriptor_, F_FULLFSYNC) != -1) {
            return true;
        }
#endif
        int result = -1;
        do {
            result = ::fsync(descriptor_);
        } while (result == -1 && errno == EINTR);
        return result == 0;
    }

private:
    int descriptor_;
};

#endif

} // namespace

std::unique_ptr<RecorderFile> FileSystemDisk::create(const std::filesystem::path& file)
{
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    auto made = NativeFile::create(file);
    if (made != nullptr) {
        try {
            flush_folder(file.parent_path());
        } catch (const std::filesystem::filesystem_error&) {
            // It is there; only a loss of power right now could take it away again.
        }
    }
    return made;
}

std::uint64_t FileSystemDisk::room(const std::filesystem::path& folder)
{
    // The folder may not have been made yet.
    std::error_code error;
    for (std::filesystem::path place = folder; !place.empty(); place = place.parent_path()) {
        const auto space = std::filesystem::space(place, error);
        if (!error) {
            return space.available;
        }
        if (place == place.parent_path()) {
            break;
        }
    }
    return std::numeric_limits<std::uint64_t>::max();
}

} // namespace evenflow::engine
