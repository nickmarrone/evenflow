// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/mixer_model.hpp>

#include <evenflow/engine/mixer.hpp>

#include <algorithm>
#include <utility>
#include <variant>

namespace evenflow::app {

MixerModel::MixerModel(ProjectEditor& editor, engine::Engine& engine)
    : editor_(editor), project_(editor.project()), engine_(engine)
{
}

engine::TrackId MixerModel::id(std::size_t track) const
{
    return project_.tracks().at(track).id;
}

std::vector<engine::TrackId> MixerModel::track_ids() const
{
    std::vector<engine::TrackId> ids;
    ids.reserve(project_.tracks().size());
    for (const engine::Track& track : project_.tracks()) {
        ids.push_back(track.id);
    }
    return ids;
}

std::optional<std::size_t> MixerModel::track_position(engine::TrackId track) const
{
    const auto& tracks = project_.tracks();
    const auto found = std::ranges::find(tracks, track, &engine::Track::id);
    if (found == tracks.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - tracks.begin());
}

MixerModel::StripView MixerModel::strip(std::size_t track) const
{
    const engine::Track& column = project_.tracks().at(track);
    StripView view{.name = column.name,
                   .colour = column.colour,
                   .volume_db = column.mixer.volume_db,
                   .pan = column.mixer.pan,
                   .mute = column.mixer.mute,
                   .solo = column.mixer.solo,
                   .modulated = std::ranges::any_of(project_.amounts(), [&column](const auto& amount) {
                       const auto* volume =
                           std::get_if<engine::TrackVolumeDestination>(&amount.destination);
                       return volume != nullptr && volume->track == column.id;
                   }),
                   .modulated_volume_db = std::nullopt};
    if (view.modulated) {
        view.modulated_volume_db = engine_.modulated_volume_db(column.id);
    }
    return view;
}

void MixerModel::set_volume_db(std::size_t track, double volume_db, Gesture gesture)
{
    editor_.edit(
        "Change Volume", [&] { project_.set_track_volume(id(track), volume_db); }, gesture,
        Delivery::mixer());
}

void MixerModel::set_pan(std::size_t track, double pan, Gesture gesture)
{
    editor_.edit(
        "Change Pan", [&] { project_.set_track_pan(id(track), pan); }, gesture, Delivery::mixer());
}

void MixerModel::set_mute(std::size_t track, bool mute)
{
    editor_.edit(
        mute ? "Mute Track" : "Unmute Track", [&] { project_.set_track_mute(id(track), mute); },
        {}, Delivery::mixer());
}

void MixerModel::toggle_solo(std::size_t track, bool add)
{
    const engine::TrackId target = id(track);
    const bool solo = !project_.track(target).mixer.solo;
    editor_.edit(
        solo ? "Solo Track" : "Unsolo Track",
        [&] { project_.set_track_solo(target, solo, !add); }, {}, Delivery::mixer());
}

void MixerModel::set_main_volume_db(double volume_db, Gesture gesture)
{
    editor_.edit(
        "Change Main Volume", [&] { project_.set_main_volume(volume_db); }, gesture,
        Delivery::mixer());
}

void MixerModel::poll_meters(double seconds)
{
    const auto& tracks = project_.tracks();
    // A meter belongs to a track: one whose track is not at its place any more
    // (added, removed or moved) starts from silence.
    std::vector<engine::TrackId> ids;
    ids.reserve(tracks.size());
    for (const engine::Track& track : tracks) {
        ids.push_back(track.id);
    }
    if (ids != metered_) {
        std::vector<MeterModel> meters(ids.size());
        for (std::size_t n = 0; n < ids.size(); ++n) {
            const auto previous = std::find(metered_.begin(), metered_.end(), ids[n]);
            if (previous != metered_.end()) {
                meters[n] = track_meters_[static_cast<std::size_t>(previous - metered_.begin())];
            }
        }
        track_meters_ = std::move(meters);
        metered_ = std::move(ids);
    }
    for (std::size_t n = 0; n < track_meters_.size(); ++n) {
        track_meters_[n].update(engine_.track_level(metered_[n]), seconds);
    }
    main_meter_.update(engine_.main_level(), seconds);
}

MeterModel::View MixerModel::track_meter(std::size_t track) const
{
    (void)id(track); // out_of_range for a track there is not
    return track < track_meters_.size() ? track_meters_[track].view() : MeterModel::View{};
}

void MixerModel::reset_clip(std::size_t track)
{
    (void)id(track);
    if (track < track_meters_.size()) {
        track_meters_[track].reset_clip();
    }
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
