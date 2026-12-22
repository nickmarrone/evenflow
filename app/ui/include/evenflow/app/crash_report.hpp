// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/status_model.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

class PluginCatalog;

// What the app was doing, for a report (UI-39): kept ready for the one a crash writes, and
// the whole of the one the user asks for (UI-40).
struct Situation {
    std::string version;
    std::string commit;
    std::string system;
    std::string audio;   // the audio status line
    std::string display; // its size and scale, and what draws
    double cpu_load = 0.0; // of a block's time, 1 being all of it
    std::uint64_t dropouts = 0;
    std::vector<std::string> plugins; // plugins_of()
    std::vector<StatusModel::Entry> problems;
    std::vector<std::string> actions; // last_actions()
};

// As lines of text. A line that can hold the name of a folder, a file or a track begins
// with "~", so that report_text() can leave it out.
[[nodiscard]] std::string describe(const Situation& situation);

// The Project's plugins, each once: "Name 1.2.0, CLAP, 3 times". The version is what the
// scan found; without one it says so.
[[nodiscard]] std::vector<std::string> plugins_of(const engine::Project& project,
                                                  const PluginCatalog& catalog);

// The last steps done, the latest first: their names, which hold none of the user's.
[[nodiscard]] std::vector<std::string> last_actions(const UndoHistory& history,
                                                    std::size_t most = 20);

// The report as it is shown and saved: with the names of folders, files and tracks, or
// without them and saying how many lines are left out.
[[nodiscard]] std::string report_text(const std::string& report, bool with_names);

// The report below what the user wrote about it, as it is saved: what they were doing and
// what is broken, in their words. A question left open says so.
[[nodiscard]] std::string with_answers(const std::string& doing, const std::string& broken,
                                       const std::string& report);

// The reports of crashes in Evenflow's folder: "new-<name>.txt" until the user has dealt
// with it, then "<name>.txt".
class CrashReports {
public:
    static constexpr std::size_t most_kept = 10;

    explicit CrashReports(std::filesystem::path folder) : folder_(std::move(folder)) {}

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }
    // The latest one not dealt with, if any.
    [[nodiscard]] std::optional<std::filesystem::path> waiting() const;
    // None of those waiting now is offered again.
    void dealt_with() const;
    // Removes all but the latest ones.
    void drop_old() const;

private:
    // The latest first. A folder that cannot be read has none.
    [[nodiscard]] std::vector<std::filesystem::path> all() const;

    std::filesystem::path folder_;
};

} // namespace evenflow::app
