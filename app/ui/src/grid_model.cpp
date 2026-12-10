// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grid_model.hpp>

#include <evenflow/engine/audio_file.hpp>

#include <exception>
#include <filesystem>

namespace evenflow::app {

GridModel::GridModel(engine::Project& project, engine::Engine& engine)
    : project_(project), engine_(engine)
{
}

std::string GridModel::track_name(std::size_t track) const
{
    return project_.tracks().at(track).name;
}

GridModel::SlotView GridModel::slot(std::size_t track, std::size_t scene) const
{
    const engine::AudioTrack& column = project_.tracks().at(track);
    const auto& clip = column.slots.at(scene).clip;
    if (!clip) {
        return {};
    }
    SlotView view{.filled = true, .name = clip->name};
    const engine::TrackPlayback playback = engine_.playback(column.id);
    if (playback.clip == clip->id) {
        view.playing = true;
        const auto frames = clip->audio->frames();
        view.progress = frames == 0 ? 1.0
                                    : static_cast<double>(playback.position)
                                          / static_cast<double>(frames);
    }
    return view;
}

std::string GridModel::import_file(std::size_t track, std::size_t scene,
                                   const std::filesystem::path& file)
{
    try {
        (void)project_.import_audio_clip(project_.tracks().at(track).id, scene, file);
    } catch (const engine::AudioFileError& error) {
        return error.what();
    } catch (const std::filesystem::filesystem_error& error) {
        const std::u8string name = file.filename().u8string();
        return "\"" + std::string(reinterpret_cast<const char*>(name.data()), name.size())
               + "\" could not be copied into the Project: " + error.code().message();
    } catch (const std::exception& error) {
        return error.what();
    }
    engine_.update(project_);
    return {};
}

void GridModel::remove_clip(std::size_t track, std::size_t scene)
{
    project_.remove_clip(project_.tracks().at(track).id, scene);
    engine_.update(project_);
}

void GridModel::launch(std::size_t track, std::size_t scene)
{
    const engine::AudioTrack& column = project_.tracks().at(track);
    if (const auto& clip = column.slots.at(scene).clip) {
        (void)engine_.launch_clip(column.id, clip->id);
    }
}

void GridModel::stop(std::size_t track)
{
    (void)engine_.stop_track(project_.tracks().at(track).id);
}

} // namespace evenflow::app
