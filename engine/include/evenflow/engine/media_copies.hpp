// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The files that Save As cannot link into the new Project folder, copied there on a thread of
// their own (PRJ-52), before save_project_as() does the rest.

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace evenflow::engine {

class MediaCopies {
public:
    struct File {
        std::filesystem::path from;
        std::filesystem::path to;
    };
    enum class State : std::uint8_t { running, done, failed };

    // Begins. A `from` that is not there is left out. Throws as require_new_folder() does.
    MediaCopies(std::vector<File> files, std::filesystem::path folder);
    // If it still runs, it ends, and takes away what it wrote.
    ~MediaCopies();
    MediaCopies(const MediaCopies&) = delete;
    MediaCopies& operator=(const MediaCopies&) = delete;
    MediaCopies(MediaCopies&&) = delete;
    MediaCopies& operator=(MediaCopies&&) = delete;

    [[nodiscard]] State state() const noexcept { return state_.load(std::memory_order_acquire); }
    // How much of it is copied, 0 to 1.
    [[nodiscard]] double progress() const noexcept;
    // Once it is done: what is there now and has reached the disk.
    [[nodiscard]] const std::set<std::filesystem::path>& copied() const noexcept
    {
        return copied_;
    }
    // Why it failed, for the user, once it has. Nothing is left of what it wrote then.
    [[nodiscard]] const std::string& failure() const noexcept { return failure_; }

private:
    void run() noexcept;
    void copy(const File& file);
    void take_away() noexcept;

    std::vector<File> files_;
    std::filesystem::path folder_;
    bool existed_;
    std::uint64_t bytes_ = 0;
    std::atomic<std::uint64_t> done_{0};
    std::atomic<bool> cancelled_{false};
    // The thread's until state_ says that it has ended.
    std::set<std::filesystem::path> copied_;
    std::string failure_;
    std::atomic<State> state_{State::running};
    std::thread thread_; // last, so everything above exists before it starts
};

// Throws std::filesystem::filesystem_error if a new Project cannot be made in `folder`, because
// there is something in it.
void require_new_folder(const std::filesystem::path& folder);

// Whether `file` can be linked into `folder`, which need not be there yet, and so need not be
// copied.
[[nodiscard]] bool can_link(const std::filesystem::path& file,
                            const std::filesystem::path& folder) noexcept;

} // namespace evenflow::engine
