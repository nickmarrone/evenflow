// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/project_session.hpp>

#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/project_file.hpp>

#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace evenflow::app {

ProjectSession::ProjectSession(engine::Engine& engine, std::filesystem::path scratch_folder,
                               engine::MediaServices services, Clock clock)
    : engine_(engine),
      services_(std::move(services)),
      clock_(clock ? std::move(clock) : Clock([] { return engine::Autosaver::Time::clock::now(); })),
      autosaver_(autosave_worker_, clock_())
{
    auto project = std::make_unique<engine::Project>(std::move(scratch_folder),
                                                     engine::Project::default_scene_count,
                                                     services_);
    (void)project->add_audio_track("Audio 1");
    show(std::move(project));
    saved_document_ = engine::project_document(*project_);
    history_->mark_saved();
}

ProjectSession::~ProjectSession() = default;

std::string ProjectSession::title() const
{
    if (untitled_) {
        return "Untitled";
    }
    const std::u8string name = project_->folder().filename().u8string();
    return {reinterpret_cast<const char*>(name.data()), name.size()};
}

bool ProjectSession::has_unsaved_changes() const
{
    return engine::project_document(*project_) != saved_document_;
}

void ProjectSession::save()
{
    if (untitled_) {
        throw std::logic_error("an untitled Project is saved with Save As");
    }
    // The plugins' state first, with the document; a recovered Project's state
    // that the plugins could not give is carried from its recovery copy.
    engine::save_project(*project_, {}, plugin_states());
    recovered_ = false;
    engine_.set_plugin_state_folders(state_folders());
    migrated_from_.reset();
    saved_document_ = engine::project_document(*project_);
    history_->mark_saved();
    autosaver_.saved(saved_document_, clock_());
}

void ProjectSession::save_as(const std::filesystem::path& folder)
{
    engine::save_project_as(*project_, folder, {}, plugin_states());
    recovered_ = false;
    engine_.set_plugin_state_folders(state_folders());
    migrated_from_.reset();
    saved_document_ = engine::project_document(*project_);
    history_->mark_saved();
    untitled_ = false;
    watch_for_autosave();
}

bool ProjectSession::has_recovery(const std::filesystem::path& folder)
{
    return engine::recovery_available(folder);
}

void ProjectSession::open(const std::filesystem::path& folder)
{
    // Read first, so a Project that cannot be opened changes nothing.
    auto opened = engine::open_project_migrating(folder, services_);
    install(std::make_unique<engine::Project>(std::move(opened.project)), false);
    migrated_from_ = opened.migrated_from;
    saved_document_ = engine::project_document(*project_);
    history_->mark_saved();
}

void ProjectSession::open_recovered(const std::filesystem::path& folder)
{
    install(std::make_unique<engine::Project>(engine::read_recovery(folder, services_)), true);
    // Unsaved until saved (PRJ-22): measured from the saved document, or from
    // nothing if there is none.
    std::ifstream saved(folder / engine::project_document_name, std::ios::binary);
    saved_document_.assign(std::istreambuf_iterator<char>(saved), std::istreambuf_iterator<char>());
    // A save writes over the saved document, not the recovery copy: if that is
    // an older one, the first save asks (PRJ-2).
    migrated_from_ = engine::older_schema_version(saved_document_);
}

void ProjectSession::install(std::unique_ptr<engine::Project> project, bool recovered)
{
    recovered_ = recovered;
    // Stop, then return to the start (TR-2), so nothing of the old Project
    // plays on in the new one.
    (void)engine_.transport().stop();
    (void)engine_.transport().stop();
    show(std::move(project));
    untitled_ = false;
    watch_for_autosave();
}

std::vector<std::filesystem::path> ProjectSession::state_folders() const
{
    std::vector<std::filesystem::path> folders;
    if (recovered_) {
        folders.push_back(engine::autosave_state_folder(project_->folder()));
    }
    folders.push_back(project_->folder() / "state");
    return folders;
}

engine::PluginStateSource ProjectSession::plugin_states()
{
    return engine::PluginStateSource{
        .current = [this](engine::DeviceId device) { return engine_.plugin_state(device); },
        .folders = state_folders()};
}

void ProjectSession::watch_for_autosave()
{
    autosaver_.watch(project_->folder(), engine::project_document(*project_), clock_());
}

void ProjectSession::poll_autosave()
{
    if (!untitled_) {
        (void)autosaver_.poll(*project_, clock_(), plugin_states());
    }
}

void ProjectSession::set_default_stretch_mode(engine::StretchMode mode)
{
    default_stretch_mode_ = mode;
    grid_->set_default_stretch_mode(mode);
}

void ProjectSession::set_reference_media_in_place(bool reference)
{
    reference_media_in_place_ = reference;
    grid_->set_reference_media_in_place(reference);
}

void ProjectSession::show(std::unique_ptr<engine::Project> project)
{
    // The models and the history refer to the Project: gone before it is
    // replaced. The history starts empty (PRJ-31).
    mixer_.reset();
    grid_.reset();
    history_.reset();
    project_ = std::move(project);
    ++generation_;
    // A different Project: its plugins load afresh, each with its own state.
    engine_.forget_plugins();
    engine_.set_plugin_state_folders(state_folders());
    engine_.update(*project_);
    engine_.transport().set_tempo(project_->tempo());
    history_ = std::make_unique<UndoHistory>(*project_);
    grid_ = std::make_unique<GridModel>(*project_, engine_, history_.get());
    grid_->set_default_stretch_mode(default_stretch_mode_);
    grid_->set_reference_media_in_place(reference_media_in_place_);
    mixer_ = std::make_unique<MixerModel>(*project_, engine_, history_.get());
}

bool ProjectSession::undo()
{
    if (!history_->undo()) {
        return false;
    }
    restored();
    return true;
}

bool ProjectSession::redo()
{
    if (!history_->redo()) {
        return false;
    }
    restored();
    return true;
}

bool ProjectSession::go_to(std::size_t position)
{
    if (!history_->go_to(position)) {
        return false;
    }
    restored();
    return true;
}

void ProjectSession::restored()
{
    // One new render graph, as for any edit: what both documents hold keeps
    // its ids, so it plays on; plugins load and unload as the graph says.
    engine_.update(*project_);
    engine_.transport().set_tempo(project_->tempo());
}

void ProjectSession::set_tempo(engine::Tempo tempo, Gesture gesture)
{
    project_->set_tempo(tempo);
    engine_.transport().set_tempo(tempo);
    history_->record("Change Tempo", gesture);
}

void ProjectSession::set_time_signature(engine::TimeSignature signature)
{
    project_->set_time_signature(signature);
    engine_.update(*project_);
    history_->record("Change Time Signature");
}

} // namespace evenflow::app
