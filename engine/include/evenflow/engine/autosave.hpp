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
// Plugin state (PRJ-13, "when autosaved") goes into the recovery copy too, as
// `autosave/state/<device id>.bin`, never over `state/`, which holds what the
// user saved (PRJ-22). The bytes are asked of the plugins on the UI thread, in
// poll() (one round trip to the Sandbox for each plugin, no disk), and written
// by the worker with the document, the state first, so a recovery copy newer
// than the saved document always has the state it names. A plugin with none to
// give (a missing one) gets no file there: restoring the copy then finds the
// saved one (the engine searches `autosave/state`, then `state`). Files for
// devices no longer in the Project are removed from `autosave/state`. Saving
// removes the whole recovery copy, state included.
//
// Not covered yet: plugin state that changes without the document changing (it is not
// noticed until something else changes).

#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/recording_list.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine {

// How often a Project with unsaved changes is autosaved, unless the user chose
// another interval (PRJ-20).
inline constexpr std::chrono::seconds autosave_interval{60};

// The same for one that is being recorded into: with what the recorder may still have in memory
// (RecorderLimits::flush), and the time it takes, this stays within the 5 s of REC-34.
inline constexpr std::chrono::milliseconds recording_copy_interval{1500};

// The recovery copy's name inside the Project folder's `autosave/` folder.
inline constexpr std::string_view autosave_document_name = "project.json";

// Where the recovery copy of the Project in `project_folder` is kept.
[[nodiscard]] std::filesystem::path autosave_document_path(
    const std::filesystem::path& project_folder);

// Where the plugin state files of the recovery copy are kept (PRJ-13, PRJ-22).
[[nodiscard]] std::filesystem::path autosave_state_folder(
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

// Removes the recovery copy, with its plugin state, if there is one. Never
// throws.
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

    // Changes the interval, which must be positive. The next autosave is the
    // new one after the last copy, save or watch().
    void set_interval(std::chrono::seconds interval);

    // Starts watching the Project kept in `folder`, whose document is
    // currently `saved_document` (as just opened or saved); the next
    // autosave is one interval after `now`.
    // `revision` says how the plugins' settings are, which the document does not:
    // another number after each change of them.
    void watch(std::filesystem::path folder, std::string saved_document, Time now,
               std::uint64_t revision = 0);

    // Stops writing recovery copies (the Project has no folder yet).
    void unwatch();

    // The Project was just saved: its document is `saved_document`, so the
    // recovery copy is stale and is removed (after any write still pending).
    void saved(std::string saved_document, Time now, std::uint64_t revision = 0);

    // The user gave up what is not saved: the recovery copy is removed (after any write
    // still pending), so that it is not offered again (PRJ-21). Should the Project stay
    // open all the same, it is copied again at the next interval.
    void given_up(Time now);

    // Whether there is a recovery copy that was made since the Project was opened or last saved.
    [[nodiscard]] bool copied() const noexcept { return copied_; }

    // Whether poll() would look at the Project now.
    [[nodiscard]] bool due(Time now) const noexcept { return folder_ && now >= next_; }

    // Call regularly from the UI thread. If an interval has passed since the
    // last autosave and the Project's document or `revision` differs from the last
    // saved or autosaved one, snapshots it and queues the write; returns true then.
    // `states` gives the plugins' state for the copy (see above): asked here,
    // on the calling thread, only when a copy is written.
    bool poll(const Project& project, Time now, const PluginStateSource& states = {},
              std::uint64_t revision = 0);

    // ---- While something is recorded ----------------------------------------------
    // What is recorded cannot be done again, so it is copied far more often than the rest
    // (REC-34). Such a copy leaves the plugins' state as the last one of poll() has it, and is
    // put into words by the worker, so that it takes the UI thread only what copying the
    // Project takes. The next poll() that is due writes one of its own.

    // Whether it is time for one: a while after the one before, if that has been written.
    [[nodiscard]] bool due_while_recording(Time now) const noexcept
    {
        return folder_ && now >= next_while_recording_ && !*writes_recording_;
    }
    // Has the worker write a copy of `so_far`, and the list of the recordings in it.
    void copy_while_recording(std::unique_ptr<const Project> so_far,
                              std::vector<ListedRecording> recordings, Time now);
    // Something was recorded and is in the Project now: the next poll() is due.
    void hurry(Time now) noexcept { next_ = now; }

    // Whether a recovery copy made since the Project was opened or last saved
    // holds the state of the plugin of `device`: the latest there is, if the
    // plugin has crashed since (PLG-12). What an earlier run left there, which the
    // user may have turned down (PRJ-21), does not count. The copy may still be
    // being written: wait_idle().
    [[nodiscard]] bool holds_state(DeviceId device) const { return states_held_.contains(device); }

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
    std::uint64_t last_revision_ = 0;
    std::set<DeviceId> states_held_;
    Time next_;
    bool copied_ = false;
    Time next_while_recording_{};
    // The worker has one to write still.
    std::shared_ptr<std::atomic<bool>> writes_recording_ =
        std::make_shared<std::atomic<bool>>(false);
    std::atomic<bool> failed_{false};
    mutable std::mutex error_mutex_;
    std::optional<std::string> error_;
};

} // namespace evenflow::engine
