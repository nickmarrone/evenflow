// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/mixer_model.hpp>

#include <evenflow/app/plugin_outputs.hpp>

#include <evenflow/engine/mixer.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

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

std::vector<engine::TrackId> MixerModel::shown_track_ids() const
{
    std::vector<engine::TrackId> ids;
    for (const std::size_t position : project_.shown_tracks()) {
        ids.push_back(project_.tracks()[position].id);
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

MixerModel::OutputView MixerModel::output_of(const engine::Track& track) const
{
    OutputView view{.chosen = track.audio_output, .group = {}, .hardware = {}, .found = true, .track = {}};
    if (track.group) {
        view.group = project_.track(*track.group).name;
    }
    for (const engine::HardwareOutput& output : engine_.hardware_outputs()) {
        view.hardware.push_back(output.name);
    }
    view.found = track.audio_output.kind != engine::AudioOutput::Kind::hardware
                 || std::ranges::find(view.hardware, track.audio_output.hardware)
                        != view.hardware.end();
    if (track.audio_output.kind == engine::AudioOutput::Kind::track) {
        view.track = project_.track(track.audio_output.track).name;
    }
    return view;
}

std::vector<TrackChoice> MixerModel::output_tracks(std::size_t track) const
{
    const engine::TrackId from = id(track);
    std::vector<TrackChoice> choices;
    for (const engine::Track& to : project_.tracks()) {
        if (to.id != from && to.kind == engine::TrackKind::audio) {
            const auto output = engine::AudioOutput::to_track(to.id);
            choices.push_back({.id = to.id,
                               .name = to.name,
                               .loop = loop_text(project_, project_.loop_of_output(from, output))});
        }
    }
    return choices;
}

std::string MixerModel::default_output_loop(std::size_t track) const
{
    return loop_text(project_, project_.loop_of_output(id(track), {}));
}

std::vector<TrackChoice> MixerModel::input_tracks(std::size_t track) const
{
    const engine::TrackId to = id(track);
    std::vector<TrackChoice> choices;
    const std::optional<engine::PluginOutput>& chosen = project_.tracks()[track].audio_input.output;
    for (const engine::Track& from : project_.tracks()) {
        if (from.id == to) {
            continue;
        }
        const std::string loop = loop_text(project_, project_.loop_of_input(to, from.id));
        choices.push_back({.id = from.id, .name = from.name, .loop = loop});
        for (const engine::Device& device : from.devices) {
            const auto* const plugin = std::get_if<engine::PluginDevice>(&device);
            if (plugin == nullptr) {
                continue;
            }
            const std::vector<std::string> names = engine_.plugins().outputs(plugin->id);
            const auto add = [&](std::uint32_t number) {
                choices.push_back({.id = from.id,
                                   .name = from.name + ": " + output_name(names, number),
                                   .loop = loop,
                                   .output = engine::PluginOutput{plugin->id, number}});
            };
            for (std::uint32_t number = 1; number <= names.size(); ++number) {
                add(number);
            }
            // The one it takes is listed while the plugin is not loaded too.
            if (chosen && chosen->device == plugin->id && chosen->number > names.size()) {
                add(chosen->number);
            }
        }
    }
    return choices;
}

MixerModel::StripView MixerModel::strip(std::size_t track) const
{
    const engine::Track& column = project_.tracks().at(track);
    const engine::DestinationAmounts amounts =
        project_.amounts_to(engine::TrackVolumeDestination{column.id});
    const engine::DestinationAmounts pan =
        project_.amounts_to(engine::TrackPanDestination{column.id});
    const engine::DestinationAmounts mute =
        project_.amounts_to(engine::TrackMuteDestination{column.id});
    StripView view{.name = column.name,
                   .colour = column.colour,
                   .volume_db = column.mixer.volume_db,
                   .pan = column.mixer.pan,
                   .mute = column.mixer.mute,
                   .solo = column.mixer.solo,
                   .solo_safe = std::nullopt,
                   .modulated = amounts.offsets,
                   .driven = amounts.range,
                   .modulated_volume_db = std::nullopt,
                   .pan_modulated = pan.offsets,
                   .pan_driven = pan.range,
                   .modulated_pan = std::nullopt,
                   .mute_modulated = mute.offsets,
                   .mute_driven = mute.range,
                   .modulated_mute = std::nullopt,
                   .sends = {},
                   .output = output_of(column),
                   .input = std::nullopt,
                   .delay = column.delay};
    if (column.kind == engine::TrackKind::audio) {
        const engine::AudioInput& input = column.audio_input;
        view.input = InputView{.chosen = input,
                               .from = input.track ? project_.track(*input.track).name
                                                   : std::string{}};
        if (input.output) {
            view.input->from +=
                ": " + output_name(engine_.plugins().outputs(input.output->device),
                                   input.output->number);
        }
    }
    if (column.kind == engine::TrackKind::return_track) {
        view.solo_safe = column.mixer.solo_safe;
    }
    if (amounts.any()) {
        view.modulated_volume_db = engine_.modulated(engine::TrackVolumeDestination{column.id});
    }
    if (pan.any()) {
        view.modulated_pan = engine_.modulated(engine::TrackPanDestination{column.id});
    }
    if (mute.any()) {
        const auto now = engine_.modulated(engine::TrackMuteDestination{column.id});
        view.modulated_mute = now ? std::optional<bool>(*now >= 0.5) : std::nullopt;
    }
    for (const engine::Send& send : column.sends) {
        const engine::DestinationAmounts level =
            project_.amounts_to(engine::SendLevelDestination{column.id, send.to});
        view.sends.push_back({.to = send.to,
                              .name = project_.track(send.to).name,
                              .level_db = send.level_db,
                              .pre_fader = send.pre_fader,
                              .modulated = level.offsets,
                              .driven = level.range,
                              .modulated_level_db =
                                  level.any() ? engine_.modulated(engine::SendLevelDestination{column.id, send.to})
                                              : std::nullopt});
    }
    return view;
}

void MixerModel::set_volume_db(std::size_t track, double volume_db, Gesture gesture)
{
    if (project_.amounts_to(engine::TrackVolumeDestination{id(track)}).range) {
        return;
    }
    editor_.edit(
        "Change Volume", [&] { project_.set_track_volume(id(track), volume_db); }, gesture,
        Delivery::mixer());
}

void MixerModel::set_pan(std::size_t track, double pan, Gesture gesture)
{
    if (project_.amounts_to(engine::TrackPanDestination{id(track)}).range) {
        return;
    }
    editor_.edit(
        "Change Pan", [&] { project_.set_track_pan(id(track), pan); }, gesture, Delivery::mixer());
}

void MixerModel::set_output(std::size_t track, engine::AudioOutput output)
{
    const engine::TrackId from = id(track);
    // It was offered a moment ago, and the Project can have changed since.
    if ((output.kind == engine::AudioOutput::Kind::track && !track_position(output.track))
        || !project_.loop_of_output(from, output).empty()) {
        return;
    }
    editor_.edit("Change Output", [&] { project_.set_track_output(from, std::move(output)); });
}

void MixerModel::set_input(std::size_t track, std::optional<engine::TrackId> from,
                           engine::TapPoint tap)
{
    const engine::TrackId to = id(track);
    if (from && (!track_position(*from) || !project_.loop_of_input(to, *from).empty())) {
        return;
    }
    editor_.edit("Change Input", [&] { project_.set_track_input(to, from, tap); });
}

void MixerModel::set_input(std::size_t track, engine::TrackId from, engine::PluginOutput output)
{
    const engine::TrackId to = id(track);
    const std::optional<std::size_t> at = track_position(from);
    if (!at || project_.tracks()[*at].device<engine::PluginDevice>(output.device) == nullptr
        || !project_.loop_of_input(to, from).empty()) {
        return;
    }
    editor_.edit("Change Input", [&] { project_.set_track_input(to, from, output); });
}

void MixerModel::set_input_monitor(std::size_t track, bool monitor)
{
    editor_.edit(monitor ? "Turn On Monitor" : "Turn Off Monitor",
                 [&] { project_.set_input_monitor(id(track), monitor); });
}

namespace {

double device_rate(const engine::Engine& engine)
{
    return engine.prepared() ? static_cast<double>(engine.device_rate()) : 48'000.0;
}

} // namespace

double MixerModel::delay_limit(engine::TrackDelay::Unit unit) const
{
    return unit == engine::TrackDelay::Unit::ms
               ? engine::TrackDelay::max_ms
               : std::round(engine::TrackDelay::max_ms * device_rate(engine_) / 1000.0);
}

ControlSpec MixerModel::delay_control(engine::TrackDelay::Unit unit, double limit)
{
    const bool ms = unit == engine::TrackDelay::Unit::ms;
    return {.min = -limit,
            .max = limit,
            .default_value = 0.0,
            .unit = ms ? "ms" : "smp",
            .decimals = ms ? 1 : 0};
}

void MixerModel::set_delay(std::size_t track, double amount)
{
    const engine::TrackDelay::Unit unit = project_.track(id(track)).delay.unit;
    const double limit = delay_limit(unit);
    editor_.edit("Set Track Delay", [&] {
        project_.set_track_delay(
            id(track), {.amount = std::clamp(amount, -limit, limit), .unit = unit});
    });
}

void MixerModel::set_delay_unit(std::size_t track, engine::TrackDelay::Unit unit)
{
    const engine::TrackDelay now = project_.track(id(track)).delay;
    if (now.unit == unit) {
        return;
    }
    const double rate = device_rate(engine_);
    const double amount = unit == engine::TrackDelay::Unit::samples
                              ? std::round(now.amount * rate / 1000.0)
                              : now.amount * 1000.0 / rate;
    editor_.edit("Set Track Delay Unit", [&] {
        project_.set_track_delay(id(track), {.amount = amount, .unit = unit});
    });
}

void MixerModel::set_mute(std::size_t track, bool mute)
{
    if (project_.amounts_to(engine::TrackMuteDestination{id(track)}).range) {
        return;
    }
    editor_.edit(
        mute ? "Mute Track" : "Unmute Track", [&] { project_.set_track_mute(id(track), mute); },
        {}, Delivery::mixer());
}

void MixerModel::set_send_level(std::size_t track, engine::TrackId to, double level_db,
                                Gesture gesture)
{
    if (project_.amounts_to(engine::SendLevelDestination{id(track), to}).range) {
        return;
    }
    editor_.edit(
        "Change Send", [&] { project_.set_send_level(id(track), to, level_db); }, gesture,
        Delivery::mixer());
}

void MixerModel::set_send_pre_fader(std::size_t track, engine::TrackId to, bool pre_fader)
{
    editor_.edit(
        pre_fader ? "Make Send Pre-Fader" : "Make Send Post-Fader",
        [&] { project_.set_send_pre_fader(id(track), to, pre_fader); }, {}, Delivery::mixer());
}

void MixerModel::toggle_solo(std::size_t track, bool add)
{
    const engine::TrackId target = id(track);
    const bool solo = !project_.track(target).mixer.solo;
    editor_.edit(
        solo ? "Solo Track" : "Unsolo Track",
        [&] { project_.set_track_solo(target, solo, !add); }, {}, Delivery::mixer());
}

void MixerModel::toggle_solo_safe(std::size_t track)
{
    const engine::TrackId target = id(track);
    const bool safe = !project_.track(target).mixer.solo_safe;
    editor_.edit(
        safe ? "Make Return Solo Safe" : "Make Return Not Solo Safe",
        [&] { project_.set_solo_safe(target, safe); }, {}, Delivery::mixer());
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

ControlSpec MixerModel::mute_control()
{
    return {.min = 0.0, .max = 1.0, .default_value = 0.0, .unit = {}, .decimals = 0};
}

ControlSpec MixerModel::send_control()
{
    ControlSpec control = volume_control();
    control.max = engine::Send::max_level_db;
    control.default_value = volume_floor_db;
    return control;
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
