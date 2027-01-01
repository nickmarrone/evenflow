// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::app {

// A file in the browser's folders that Evenflow can read (BRW-2).
struct SoundFile {
    std::filesystem::path path;
    std::uint64_t bytes = 0;
    std::int64_t changed = 0; // the file's time of change, as the system counts it
    bool midi = false;        // which has none of these:
    double seconds = 0.0;
    std::uint32_t sample_rate = 0;
    std::uint32_t channels = 0;
    double bpm = 0.0;    // 0 where the file does not say
    std::string content; // quick_content_id(), by which its tags are kept (BRW-5)

    friend bool operator==(const SoundFile&, const SoundFile&) = default;
};

// The list of the files in the folders that the user added to the browser (BRW-4). Each folder
// is read on a thread of its own, so that one that does not answer holds up nothing (BRW-11),
// and is kept in the user's cache: at the next start the list is there at once, and only what
// has changed since is read again.
//
// UI thread only.
class SoundIndex {
public:
    // `cache` is a folder, made when there is something to keep; none keeps nothing.
    explicit SoundIndex(std::filesystem::path cache);
    ~SoundIndex(); // waits for no folder
    SoundIndex(const SoundIndex&) = delete;
    SoundIndex& operator=(const SoundIndex&) = delete;

    // Those that are gone leave the list, and new ones are read.
    void set_folders(const std::vector<std::filesystem::path>& folders);

    enum class State {
        reading, // for the first time, or again: what is known is there meanwhile
        ready,
        missing, // it is not there, and what was known of it stays (BRW-4)
        silent,  // it does not answer, and is left out until it does (BRW-11)
    };
    struct Folder {
        std::filesystem::path path;
        State state = State::reading;
        std::shared_ptr<const std::vector<SoundFile>> files; // by path; never null
    };
    [[nodiscard]] const std::vector<Folder>& folders() const noexcept { return folders_; }
    // Goes up with each change of what folders() tells.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }

    // Call regularly: takes in what the threads have found, and looks for changes in the
    // folders that are ready every so often.
    void poll(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    // Now, for one that says that it is missing, or once the browser is opened.
    void look_again();

    // How long a folder may say nothing before it is silent, and how often it is looked at.
    std::chrono::milliseconds patience{3'000};
    std::chrono::milliseconds pause{30'000};

    // For tests: called on the thread of a folder before each folder in it is read.
    std::function<void(const std::filesystem::path&)> on_read;

private:
    struct Job;
    struct Watched;

    void begin(std::size_t folder, std::chrono::steady_clock::time_point now);
    [[nodiscard]] std::filesystem::path cache_file(const std::filesystem::path& folder) const;

    std::filesystem::path cache_;
    std::vector<Folder> folders_;
    std::vector<std::unique_ptr<Watched>> watched_; // of each
    std::uint64_t version_ = 0;
};

// The cache's text, and the files in it: none for text that is no such list.
[[nodiscard]] std::string to_text(const std::vector<SoundFile>& files);
[[nodiscard]] std::vector<SoundFile> sound_files_from_text(const std::string& text);

} // namespace evenflow::app
