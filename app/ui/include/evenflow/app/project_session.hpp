// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace evenflow::app {

// The Project the window shows, with the models over it, and what the File
// menu does to it: Open, Save and Save As (PRJ-1, PRJ-11).
//
// It starts with a new, untitled Project kept in a scratch folder, which
// receives imported media (AUD-2) until the first Save As gives the Project a
// folder of its own. Opening a Project replaces the Project and its models
// (references to the old ones are then dangling, so a view over them must be
// rebuilt), stops the transport, and hands the new Project and its tempo to
// the engine.
//
// UI thread only. The engine must outlive the session.
class ProjectSession {
public:
    // The time autosave measures its interval by; tests pass their own.
    using Clock = std::function<engine::Autosaver::Time()>;

    ProjectSession(engine::Engine& engine, std::filesystem::path scratch_folder,
                   engine::MediaServices services = {}, Clock clock = {});
    ~ProjectSession();

    ProjectSession(const ProjectSession&) = delete;
    ProjectSession& operator=(const ProjectSession&) = delete;
    ProjectSession(ProjectSession&&) = delete;
    ProjectSession& operator=(ProjectSession&&) = delete;

    [[nodiscard]] engine::Project& project() noexcept { return *project_; }
    [[nodiscard]] GridModel& grid() noexcept { return *grid_; }
    [[nodiscard]] MixerModel& mixer() noexcept { return *mixer_; }

    // Counts the Projects the session has shown: it changes whenever the
    // Project is replaced (a new one, an opened one). Track ids are only
    // unique within a Project, so a menu or a picker that outlives an Open
    // keeps this with the id and acts on neither if it has changed.
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }

    // True until the Project has a folder of its own: Save then needs one.
    [[nodiscard]] bool untitled() const noexcept { return untitled_; }
    // The name of the Project's folder, or "Untitled".
    [[nodiscard]] std::string title() const;

    // True if the Project differs from what was last saved, or opened (a
    // restored recovery copy differs from the saved document): the app asks
    // before closing or replacing it (UI-20). A new Project nothing has been
    // added to is not changed, so quitting it does not ask. Compares the
    // documents, which takes no I/O but is not free: call it when deciding,
    // not every frame.
    [[nodiscard]] bool has_unsaved_changes() const;

    // Writes the Project into its folder (save_project()). Throws
    // std::logic_error while untitled, and std::filesystem::filesystem_error
    // if it cannot be written.
    void save();
    // Makes `folder`, which must not exist or be empty, the Project's folder
    // (save_project_as()). Throws as save_project_as() does; the Project is
    // then unchanged.
    void save_as(const std::filesystem::path& folder);
    // Opens the Project in `folder` in place of this one (open_project()).
    // Throws engine::ProjectFileError if it cannot; the open Project is then
    // unchanged.
    void open(const std::filesystem::path& folder);

    // True if the Project in `folder` has a recovery copy newer than its saved
    // document (PRJ-21): the app then offers to restore it, open the saved
    // version, or show both, before calling open() or open_recovered().
    [[nodiscard]] static bool has_recovery(const std::filesystem::path& folder);
    // Opens the recovery copy of the Project in `folder`, as open() does. The
    // saved document is left as it is (PRJ-22): the restored Project has
    // unsaved changes until the user saves.
    void open_recovered(const std::filesystem::path& folder);

    // Call regularly (about once a second) from the UI thread: writes a
    // recovery copy when an autosave interval has passed and the Project has
    // unsaved changes (PRJ-20). The write runs on a background thread. An
    // untitled Project is not autosaved.
    void poll_autosave();
    // Waits for pending recovery copies to be written (tests, quitting).
    void finish_autosave() { autosaver_.wait_idle(); }
    [[nodiscard]] const engine::Autosaver& autosaver() const noexcept { return autosaver_; }

private:
    void show(std::unique_ptr<engine::Project> project);
    void install(std::unique_ptr<engine::Project> project);
    void watch_for_autosave();

    engine::Engine& engine_;
    engine::MediaServices services_;
    std::unique_ptr<engine::Project> project_;
    std::unique_ptr<GridModel> grid_;
    std::unique_ptr<MixerModel> mixer_;
    bool untitled_ = true;
    std::uint64_t generation_ = 0;
    Clock clock_;
    // The document as last saved or opened, which changes are measured from.
    std::string saved_document_;
    engine::BackgroundWorker autosave_worker_;
    engine::Autosaver autosaver_;
};

} // namespace evenflow::app
