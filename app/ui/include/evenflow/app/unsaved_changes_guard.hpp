// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/media_copies.hpp>

#include <evenflow/app/project_session.hpp>

#include <filesystem>
#include <functional>
#include <set>
#include <memory>
#include <cstdint>
#include <optional>
#include <string>

namespace evenflow::app {

// What the app does before it closes the Project or opens another: if there
// are unsaved changes (ProjectSession::has_unsaved_changes()), it asks whether
// to save them first, discard them or cancel (UI-20).
//
//   - Save writes the Project; a Project never saved asks for its folder,
//     which is Save As. Cancelling that chooser, or a Save that fails,
//     cancels the whole request: nothing closes.
//   - Discard goes on without saving. If recordings go with a Project never saved, it says
//     how long they are and asks once more (REC-28).
//   - Cancel goes nowhere.
//
// The first save over a Project that was migrated from an older document
// (ProjectSession::migrated_from(), PRJ-2) asks first, whoever saves it: the
// older Evenflow could not read what is written. Declining writes nothing and
// goes nowhere. Save As to a new folder does not ask: it leaves the older
// document alone.
//
// The questions are asked through `Prompts`, which the window implements and
// tests replace. Each prompt answers through its callback, at once or later
// (a dialog), so the guard never blocks. A second request while one is
// waiting for an answer is refused, so quitting twice does not stack two
// questions. What `proceed` does (delete the scratch folder that holds a
// never-saved Project's media, replace the Project) happens only from there,
// after the answer.
//
// UI thread only. The session must outlive the guard.
class UnsavedChangesGuard {
public:
    enum class Answer { save, discard, cancel };

    struct Prompts {
        // Asks "save the changes to <title>?"; replies once.
        std::function<void(const std::string& title, std::function<void(Answer)> reply)> ask;
        // Opens the chooser for Save As's new folder; replies with the folder,
        // or nothing if the user cancelled.
        std::function<void(std::function<void(std::optional<std::filesystem::path>)> reply)>
            choose_folder;
        // Says why a save failed: in the status bar, not a dialog (UI-22).
        std::function<void(const std::string& message)> report_error;
        // Asks whether to save over the older document the Project was
        // migrated from (`from_version`), which an older Evenflow could not
        // then open; replies true to save.
        std::function<void(const std::string& title, int from_version,
                           std::function<void(bool)> reply)>
            confirm_overwrite;
        // Asks whether that many seconds of recordings may be deleted, with the Project that
        // was never saved (REC-28); replies true to go on. Without it nobody is asked.
        std::function<void(double seconds, std::function<void(bool)> reply)> confirm_loss = {};
    };

    static constexpr std::uintmax_t default_background_bytes = 32U << 20U;
    // `may_link` is for tests: without it every file is copied.
    UnsavedChangesGuard(ProjectSession& session, Prompts prompts,
                        std::uintmax_t background_bytes = default_background_bytes,
                        bool may_link = true);

    // Runs `proceed` when the Project may be replaced or closed: now if it has
    // no unsaved changes, else after the user saves or discards. Returns false,
    // and does nothing, if a request is already waiting for the user.
    bool request(std::function<void()> proceed);

    // Saves the Project as the Save and Save As commands do: asks first if
    // it was migrated, asks for a folder if it was never saved. `done` is told
    // whether it was saved; a failure is reported through the prompts. Returns
    // false, and does nothing, if a request is already waiting for the user.
    bool save(std::function<void(bool saved)> done = {});

    // Save As, to a folder that the user is asked for. `done` is told as with save().
    bool save_as(std::function<void(bool saved)> done = {});

    // Files that cannot be linked into the new folder are copied there first, in the background
    // (PRJ-52), if they are `background_bytes` or more: it is waiting() all that while. To be
    // called now and then; it goes on once they are there.
    void poll();
    // How much of them is copied, 0 to 1; nothing if none are.
    [[nodiscard]] std::optional<double> saving() const;

    // True from the question until it is answered and acted on.
    [[nodiscard]] bool waiting() const noexcept { return waiting_; }

private:
    void answered(Answer answer, std::function<void()> proceed);
    void save_now(std::function<void(bool)> done);
    void write(const std::function<void(bool)>& done);
    void ask_folder(std::function<void(bool)> done);
    void save_into(const std::filesystem::path& folder, const std::function<void(bool)>& done);
    void write_into(const std::filesystem::path& folder,
                    const std::set<std::filesystem::path>& copied,
                    const std::function<void(bool)>& done);
    void finish(bool go_on, const std::function<void()>& proceed);

    ProjectSession& session_;
    Prompts prompts_;
    std::uintmax_t background_bytes_;
    bool may_link_;
    bool waiting_ = false;
    // The Save As whose files are being copied.
    struct Saving {
        std::filesystem::path folder;
        std::function<void(bool)> done;
        std::unique_ptr<const engine::MediaCopies> copies;
    };
    std::unique_ptr<Saving> saving_;
};

} // namespace evenflow::app
