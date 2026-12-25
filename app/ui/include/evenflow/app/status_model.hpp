// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/hardware_cables.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/problem.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/transport.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// What the status bar shows (UI-22): the problems that need the user, in the
// order they first happened, each in words. A problem that happens again is
// not listed twice but counted. Nothing here opens a dialog: the status bar
// only displays this list, so nothing interrupts playback. There is one for as
// long as the app runs: whoever finds a problem reports it here, whether or not
// anything shows it yet (Upkeep does so for the engine and the Project).
//
// UI thread only.
class StatusModel {
public:
    struct Entry {
        int id = 0; // stable while the entry is listed
        engine::Problem problem; // the latest occurrence
        std::string message;
        int count = 1; // how many times it happened
        std::uint64_t last = 0; // higher the later it last happened
    };

    // Lists a problem, or counts it again if the same kind and subject is
    // already listed.
    void report(const engine::Problem& problem);
    // The same, with a message of the caller's own: for a problem the UI
    // thread finds itself (the audio device failed to open), where the reason
    // is text a Problem cannot carry. A repeat replaces the earlier message.
    void report(const engine::Problem& problem, std::string message);

    // Takes every problem the engine has posted since the last call, and lists it
    // with the names `project` has for what it is about. Returns how many it took.
    std::size_t drain(engine::Engine& engine, const engine::Project& project);

    // Removes the missing plugins the engine no longer misses: found by a scan
    // since, replaced, or taken out of the Project. Returns whether any were.
    bool drop_found_plugins(const engine::PluginHost& host);

    // Removes the lost clock once the transport is in time with it again, or has
    // stopped (SYNC-13). Returns whether it was listed.
    bool drop_regained_clock(const engine::TransportState& transport);

    // Lists the plugins that loaded without their state (PRJ-13): its file could
    // not be read, or the plugin refused it, so they are at their defaults.
    // Drops one when it is no longer so (taken out of the Project, or the Project
    // replaced). Each is listed once, and a dismissed one stays dismissed while it
    // is still so. Returns whether the list changed.
    bool sync_plugin_state(const engine::PluginHost& host);

    // Lists the plugins of `project` that crashed (PLG-12), as one entry however
    // many there are: those of one Sandbox go together. It takes the place of the
    // one that said the Sandbox was late, which is how a crash begins. Dropped
    // once they are reloaded or gone; dismissed, it comes back if others crash.
    void sync_crashed_plugins(const engine::PluginHost& host, const engine::Project& project);

    // Lists the media files that clips name and that are missing or unusable
    // (AUD-50, UI-22): one entry for each file, naming it and saying why and how
    // many clips play silence for it, with a clip that names it as the
    // problem's subject. Drops an entry once its file is found, linked or no
    // longer named. Each is listed once, and a dismissed one stays dismissed
    // while the file stays missing. Returns whether the list changed.
    bool sync_media(const engine::Project& project);

    // The same for the Hardware Devices that are joined to what the audio device does not
    // have (HWD-11): one entry for each.
    bool sync_hardware(const engine::Project& project, const HardwareThere& there);

    // Follows a problem that lasts (a failing autosave): `message` says why it
    // holds, or is empty when it does not. It is listed once, not counted each
    // time, and a dismissed one stays dismissed until its message changes.
    void follow(engine::ProblemKind kind, const std::optional<std::string>& message);

    // Lists `messages` as the problems of this kind there are now, in place of
    // the ones listed before (what the scan for plugins found).
    void replace(engine::ProblemKind kind, const std::vector<std::string>& messages);

    // The file that a problem of missing media is about, as the clips of `project` name
    // it; none for any other problem, or once no clip names it.
    [[nodiscard]] static std::optional<std::filesystem::path>
    missing_file(const Entry& entry, const engine::Project& project);

    // Another Project was opened: drops the problems that were about the one
    // before, and keeps the app's own (the audio device, the preferences).
    void project_replaced();

    // Lists the dropouts there were since the last call, `total` being all there were
    // since the audio started, as one entry with their count.
    void follow_dropouts(std::uint64_t total);
    // How many there were since they were last reset, also after the entry was
    // dismissed.
    [[nodiscard]] std::uint64_t dropouts() const noexcept { return dropouts_; }
    // Counts them from none again, and drops their entry.
    void reset_dropouts();

    void dismiss(int id);
    // Removes the entry for a problem that has been dealt with (the audio device
    // opened after all), if it is listed.
    void resolve(engine::ProblemKind kind, std::uint32_t subject = 0);

    [[nodiscard]] const std::vector<Entry>& entries() const noexcept { return entries_; }

    // The same, the worst first (UI-58): a crash, a clipping CV output, a lost clock, a
    // missing file, dropouts, then all others; of two of a kind the one that happened
    // last.
    [[nodiscard]] std::vector<Entry> worst_first() const;

    // What the user can do about a problem from the list (UI-58), beside dismissing it.
    enum class Action : std::uint8_t {
        reload,
        search_folder,
        link_file,
        settings,
        reset,
        place_recordings, // those found (PRJ-50)
        leave_recordings,
    };
    [[nodiscard]] static std::vector<Action> actions_for(const Entry& entry);

    // A problem's message in two parts: what happened, and what that means.
    struct Wording {
        std::string title;
        std::string detail; // may be empty
    };
    [[nodiscard]] static Wording worded(const Entry& entry);

    // Changes whenever entries() does, so a view knows when to draw it again.
    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }

    // A problem in words.
    [[nodiscard]] static std::string describe(const engine::Problem& problem);
    // The same with the names of the Device and the tracks it is about, as far as
    // `project` still has them (SIG-5).
    [[nodiscard]] static std::string describe(const engine::Problem& problem,
                                              const engine::Project& project);

private:
    // Removes the entries `gone` is true for. Returns whether any were.
    template <typename Predicate>
    bool drop(Predicate gone)
    {
        const bool any = std::erase_if(entries_, gone) > 0;
        revision_ += any ? 1 : 0;
        return any;
    }

    std::vector<Entry> entries_;
    int next_id_ = 1;
    std::uint64_t reports_ = 0;
    std::uint64_t dropouts_seen_ = 0; // of the audio that runs
    std::uint64_t dropouts_ = 0;
    std::uint64_t revision_ = 0;
    // The problems follow() was told hold, with their messages.
    std::map<engine::ProblemKind, std::string> followed_;
    // sync_crashed_plugins() listed a crash the last time it was called.
    bool crash_just_listed_ = false;
    // The devices listed for a refused state, so one dismissed is not listed
    // again while it stays refused.
    std::vector<engine::DeviceId> state_refused_seen_;
    // The same for missing media, by the subject of its entry.
    std::vector<std::uint32_t> media_seen_;
    std::vector<std::uint32_t> hardware_seen_;
    // Lists what lasts, `wanted` being all there is of a kind: once each, of which `seen` keeps
    // those that were. Returns whether the list changed.
    struct Lasting {
        engine::Problem problem;
        std::string message;
    };
    bool sync(engine::ProblemKind kind, const std::vector<Lasting>& wanted,
              std::vector<std::uint32_t>& seen);
};

} // namespace evenflow::app
