// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/media_search_service.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace evenflow::app {

// What the user does about media that is missing (AUD-50, UI-22), without
// widgets: point at the file, or at folders to search.
//
// Choosing a file relinks every clip that names the missing one. A search goes
// through the chosen folders and their subfolders on a thread of its own, for
// every missing file at once, and a later poll() takes its outcome: a file
// with one match is linked by itself; one with several is listed in choices()
// for the user to pick from; one with none is listed in not_found(), and its
// clips stay offline. A lone match is listed in choices() too, rather than
// linked, when it is not certain: the search was stopped or reached its
// limits, or another missing file has the same name. Everything linked by one
// search, or one choice, is one undo step (PRJ-30), which undo puts back
// offline and redo links again.
//
// Nothing here opens a dialog; the messages are for the status area.
//
// An outcome that arrives after another Project was opened is dropped, as the
// models over the old one are; choices that name a file no longer offline
// (linked another way, or undone) are dropped as they are found.
//
// UI thread only. The session must outlive the model.
class MediaRelinkModel {
public:
    explicit MediaRelinkModel(ProjectSession& session);

    // The files that are offline now, each once with its clips.
    [[nodiscard]] std::vector<engine::OfflineMedia> missing() const;

    // Links the clips that name `missing` to `file`, which the user chose.
    // Returns an empty string, or a message for the user saying why the file
    // was refused (not audio, or not holding what the clips play): nothing
    // changes then.
    std::string link(const std::filesystem::path& missing, const std::filesystem::path& file);

    // Begins a search of `folders` for every file that is missing now, and
    // returns at once; does nothing, and returns false, if nothing is missing,
    // no folder is given, or a search is under way or waiting to be polled.
    bool search(std::vector<std::filesystem::path> folders);
    // Stops the search; poll() then lists what it had found, and links nothing.
    void cancel_search() noexcept;
    // Whether a search runs, or its outcome is not taken yet.
    [[nodiscard]] bool searching() const noexcept { return service_.busy(); }

    // Call regularly (as on each repaint). Takes a finished search: links the
    // files with one match, as one undo step, and lists the others. Returns
    // whether anything changed.
    bool poll();

    // A missing file and its matches, for the user to pick from.
    struct Choice {
        std::filesystem::path missing;
        std::vector<std::filesystem::path> candidates;
    };
    [[nodiscard]] const std::vector<Choice>& choices() const noexcept { return choices_; }
    // Links the missing file of choice `index` to its `candidate`. Returns an
    // empty string, or the message of link(); the choice stays listed if it was
    // refused, so another candidate can be picked.
    std::string choose(std::size_t index, std::size_t candidate);
    // Gives up on choice `index`: its clips stay offline.
    void leave(std::size_t index);

    // The files the last search found nothing for, as the clips name them.
    [[nodiscard]] const std::vector<std::filesystem::path>& not_found() const noexcept
    {
        return not_found_;
    }
    // What the last search came to, in words: how many files it linked, how
    // many need a choice, and which it did not find. Empty before any search.
    [[nodiscard]] const std::string& report() const noexcept { return report_; }

private:
    ProjectSession& session_;
    MediaSearchService service_;
    // The Project that was open when the search began.
    std::uint64_t searched_ = 0;
    std::vector<Choice> choices_;
    std::vector<std::filesystem::path> not_found_;
    std::string report_;
    // The generation the lists above belong to.
    std::uint64_t listed_ = 0;
};

} // namespace evenflow::app
