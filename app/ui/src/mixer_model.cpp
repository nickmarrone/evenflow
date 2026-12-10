// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/mixer_model.hpp>

#include <evenflow/engine/mixer.hpp>

namespace evenflow::app {

MixerModel::MixerModel(engine::Project& project, engine::Engine& engine)
    : project_(project), engine_(engine)
{
}

engine::TrackId MixerModel::id(std::size_t track) const
{
    return project_.tracks().at(track).id;
}

MixerModel::StripView MixerModel::strip(std::size_t track) const
{
    const engine::AudioTrack& column = project_.tracks().at(track);
    return {.name = column.name,
            .volume_db = column.mixer.volume_db,
            .pan = column.mixer.pan,
            .mute = column.mixer.mute,
            .solo = column.mixer.solo};
}

void MixerModel::set_volume_db(std::size_t track, double volume_db)
{
    project_.set_track_volume(id(track), volume_db);
    engine_.update_mixer(project_);
}

void MixerModel::set_pan(std::size_t track, double pan)
{
    project_.set_track_pan(id(track), pan);
    engine_.update_mixer(project_);
}

void MixerModel::set_mute(std::size_t track, bool mute)
{
    project_.set_track_mute(id(track), mute);
    engine_.update_mixer(project_);
}

void MixerModel::toggle_solo(std::size_t track, bool add)
{
    const engine::TrackId target = id(track);
    project_.set_track_solo(target, !project_.track(target).mixer.solo, !add);
    engine_.update_mixer(project_);
}

void MixerModel::set_main_volume_db(double volume_db)
{
    project_.set_main_volume(volume_db);
    engine_.update_mixer(project_);
}

ControlSpec MixerModel::volume_control()
{
    return {.min = volume_floor_db,
            .max = engine::MixerStrip::max_volume_db,
            .default_value = engine::MixerStrip::default_volume_db,
            .unit = "dB",
            .decimals = 1,
            .min_text = "-inf"};
}

ControlSpec MixerModel::pan_control()
{
    return {.min = -100.0, .max = 100.0, .default_value = 0.0, .unit = "%", .decimals = 0};
}

double MixerModel::volume_from_control(double value) noexcept
{
    return value <= volume_floor_db ? engine::MixerStrip::min_volume_db : value;
}

double MixerModel::control_from_volume(double volume_db) noexcept
{
    return volume_db <= volume_floor_db ? volume_floor_db : volume_db;
}

} // namespace evenflow::app
