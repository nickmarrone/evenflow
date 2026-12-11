// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Autosave and recovery (PRJ-20..22).
//
// While a Project has unsaved changes, a recovery copy of its document is
// written into the Project folder's `autosave/` folder every interval (60
// seconds). The copy is the same document save_project() writes, so it opens
// with the same reader; it is written with write_file_durably(), so a crash
// leaves its old contents or its new ones. It is never written over
// `project.json` (PRJ-22): only the user's Save does that.
//
// There are no change hooks: "unsaved changes" means the Project's document
// differs from the one last saved or autosaved. Snapshotting is
// project_document(): in memory, no audio data and no I/O, so it is done on the
// UI thread, where the Project may be read safely. The file write goes to a
// BackgroundWorker, so neither the UI nor the audio thread ever waits for the
// disk (RT-1).
//
// Not covered yet: plugin state files (PRJ-13, #49), and a Project that has no
// folder of its own yet.

#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/project.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace evenflow::engine {

// How often a Project with unsaved changes is autosaved (PRJ-20).
inline constexpr std::chrono::seconds autosave_interval{60};

// The recovery copy's name inside the Project folder's `autosave/` folder.
inline constexpr std::string_view autosave_document_name = "project.json";

// Where the recovery copy of the Project in `project_folder` is kept.
[[nodiscard]] std::filesystem::path autosave_document_path(
    const std::filesystem::path& project_folder);

// True if `project_folder` holds a recovery copy newer than its saved document
// (or a recovery copy and no saved document) (PRJ-21). The caller then offers
// to restore it, open the saved version, or show both.
[[nodiscard]] bool recovery_available(const std::filesystem::path& project_folder);

// Reads the recovery copy as a Project kept in `project_folder` (its media are
// resolved there), as read_project_document() does. Does not change any file.
// Throws ProjectFileError if it cannot be read.
[[nodiscard]] Project read_recovery(const std::filesystem::path& project_folder,
                                    MediaServices services = {});

// Removes the recovery copy, if there is one. Never throws.
void discard_recovery(const std::filesystem::path& project_folder) noexcept;

// Writes recovery copies of one Project folder on a schedule. UI thread only,
// except that the writes run on `worker`, which must outlive the Autosaver.
// The time is passed in, so tests choose it.
class Autosaver {
public:
    using Time = std::chrono::steady_clock::time_point;

    Autosaver(BackgroundWorker& worker, Time now,
              std::chrono::seconds interval = autosave_interval);
    ~Autosaver();
    Autosaver(const Autosaver&) = delete;
    Autosaver& operator=(const Autosaver&) = delete;

    // Starts watching the Project kept in `folder`, whose document is
    // currently `saved_document` (as just opened or saved); the next
    // autosave is one interval after `now`.
    void watch(std::filesystem::path folder, std::string saved_document, Time now);

    // Stops writing recovery copies (the Project has no folder yet).
    void unwatch();

    // The Project was just saved: its document is `saved_document`, so the
    // recovery copy is stale and is removed (after any write still pending).
    void saved(std::string saved_document, Time now);

    // Call regularly from the UI thread. If an interval has passed since the
    // last autosave and the Project's document differs from the last saved or
    // autosaved one, snapshots it and queues the write; returns true then.
    bool poll(const Project& project, Time now);

    // Waits until every queued write has finished (for tests and shutdown).
    void wait_idle();

    // The last write error, if the last write failed and the Project has not
    // been saved since; it is retried at the next interval.
    [[nodiscard]] std::optional<std::string> last_error() const;

private:
    void clear_error();

    BackgroundWorker& worker_;
    std::chrono::seconds interval_;
    std::optional<std::filesystem::path> folder_;
    std::string last_document_;
    Time next_;
    std::atomic<bool> failed_{false};
    mutable std::mutex error_mutex_;
    std::optional<std::string> error_;
};

} // namespace evenflow::engine
