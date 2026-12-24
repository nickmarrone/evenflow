// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

namespace evenflow::engine {

// A file that grows while it is recorded. Others may read it meanwhile.
class RecorderFile {
public:
    RecorderFile() = default;
    virtual ~RecorderFile() = default;
    RecorderFile(const RecorderFile&) = delete;
    RecorderFile& operator=(const RecorderFile&) = delete;
    RecorderFile(RecorderFile&&) = delete;
    RecorderFile& operator=(RecorderFile&&) = delete;

    // Puts all of `bytes` at that place. False if it could not: some of them may be there, and
    // the same call may be made again.
    virtual bool write(std::uint64_t at, std::span<const char> bytes) = 0;
    // Has what was written reach the disk itself.
    virtual bool flush() = 0;
};

// What SoundRecorder writes to. The tests put one of their own here, that is slow, stands
// still, fills up or fails (TEST-19). Its calls may take as long as they like.
class RecorderDisk {
public:
    RecorderDisk() = default;
    virtual ~RecorderDisk() = default;
    RecorderDisk(const RecorderDisk&) = delete;
    RecorderDisk& operator=(const RecorderDisk&) = delete;
    RecorderDisk(RecorderDisk&&) = delete;
    RecorderDisk& operator=(RecorderDisk&&) = delete;

    // Makes the file, and the folder if need be. Null if it could not, or there is one of that
    // name.
    virtual std::unique_ptr<RecorderFile> create(const std::filesystem::path& file) = 0;
    // How many bytes there is room for in the folder. If that cannot be told, as many as can be.
    virtual std::uint64_t room(const std::filesystem::path& folder) = 0;
};

// The computer's own.
class FileSystemDisk final : public RecorderDisk {
public:
    std::unique_ptr<RecorderFile> create(const std::filesystem::path& file) override;
    std::uint64_t room(const std::filesystem::path& folder) override;
};

} // namespace evenflow::engine
