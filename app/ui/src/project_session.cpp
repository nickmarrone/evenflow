// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/project_session.hpp>

#include <evenflow/engine/project_file.hpp>

#include <stdexcept>
#include <utility>

namespace evenflow::app {

ProjectSession::ProjectSession(engine::Engine& engine, std::filesystem::path scratch_folder,
                               engine::MediaServices services)
    : engine_(engine), services_(std::move(services))
{
    auto project = std::make_unique<engine::Project>(std::move(scratch_folder),
                                                     engine::Project::default_scene_count,
                                                     services_);
    (void)project->add_audio_track("Audio 1");
    show(std::move(project));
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

void ProjectSession::save()
{
    if (untitled_) {
        throw std::logic_error("an untitled Project is saved with Save As");
    }
    engine::save_project(*project_);
}

void ProjectSession::save_as(const std::filesystem::path& folder)
{
    engine::save_project_as(*project_, folder);
    untitled_ = false;
}

void ProjectSession::open(const std::filesystem::path& folder)
{
    // Read first, so a Project that cannot be opened changes nothing.
    auto project = std::make_unique<engine::Project>(engine::open_project(folder, services_));
    // Stop, then return to the start (TR-2), so nothing of the old Project
    // plays on in the new one.
    (void)engine_.transport().stop();
    (void)engine_.transport().stop();
    show(std::move(project));
    untitled_ = false;
}

void ProjectSession::show(std::unique_ptr<engine::Project> project)
{
    // The models refer to the Project: gone before it is replaced.
    mixer_.reset();
    grid_.reset();
    project_ = std::move(project);
    engine_.update(*project_);
    engine_.transport().set_tempo(project_->tempo());
    grid_ = std::make_unique<GridModel>(*project_, engine_);
    mixer_ = std::make_unique<MixerModel>(*project_, engine_);
}

} // namespace evenflow::app
