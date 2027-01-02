// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/mixer_model.hpp>

#include <evenflow/app/held_back_text.hpp>

#include "positions.hpp"

#include <evenflow/app/plugin_outputs.hpp>

#include <evenflow/engine/mixer.hpp>

#include <algorithm>
#include <cmath>
#include <map>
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
    return ids_of(project_.tracks());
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
    return position_of(project_.tracks(), track);
}

MixerModel::OutputView MixerModel::output_of(const engine::Track& track) const
{
    OutputView view{.chosen = track.audio_output, .group = {}, .hardware = {}, .found = true, .track = {}};
    if (track.group) {
        view.group = project_.track(*track.group).name;
    }
    for (const engine::HardwareOutput& output : engine_.connections().hardware_outputs) {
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
    return strip(
        track,
        [this](const engine::ModulationDestination& destination) {
            return control_modulation(project_, engine_, destination);
        },
        [this](engine::TrackId id) -> const std::string& { return project_.track(id).name; });
}

std::vector<MixerModel::StripView> MixerModel::strips() const
{
    const StripsDrivenBy driven(project_, engine_);
    std::map<engine::TrackId, const std::string*> names;
    for (const engine::Track& track : project_.tracks()) {
        names.emplace(track.id, &track.name);
    }
    const ModulationOf modulation = [&](const engine::ModulationDestination& destination) {
        return control_modulation(project_, engine_, destination, driven.of(destination));
    };
    const NameOf name = [&](engine::TrackId id) -> const std::string& { return *names.at(id); };
    std::vector<StripView> all;
    all.reserve(track_count());
    for (std::size_t track = 0; track < track_count(); ++track) {
        all.push_back(strip(track, modulation, name));
    }
    return all;
}

MixerModel::StripView MixerModel::strip(std::size_t track, const ModulationOf& modulation,
                                        const NameOf& name) const
{
    const engine::Track& column = project_.tracks().at(track);
    StripView view{.name = column.name,
                   .colour = column.colour,
                   .volume_db = column.mixer.volume_db,
                   .pan = column.mixer.pan,
                   .mute = column.mixer.mute,
                   .solo = column.mixer.solo,
                   .solo_safe = std::nullopt,
                   .side = column.mixer.side,
                   .cued = engine_.is_cued(column.id),
                   .only_voltages = column.pitch_gate() != nullptr && !column.has_sound(),
                   .volume_modulation = modulation(engine::TrackVolumeDestination{column.id}),
                   .pan_modulation = modulation(engine::TrackPanDestination{column.id}),
                   .mute_modulation = modulation(engine::TrackMuteDestination{column.id}),
                   .sends = {},
                   .output = output_of(column),
                   .input = std::nullopt,
                   .delay = column.delay};
    if (column.kind == engine::TrackKind::audio) {
        const engine::AudioInput& input = column.audio_input;
        view.input = InputView{.chosen = input,
                               .from = input.main    ? std::string("Main")
                                       : input.track ? project_.track(*input.track).name
                                                   : input.hardware,
                               .hardware = {},
                               .found = input.hardware.empty(),
                               .waits = held_back_text(engine_, project_, column.id),
                               .waits_in_all = held_back_in_all(engine_, column.id),
                               .as_heard = column.placed_as_heard};
        for (const engine::HardwareInput& each : engine_.connections().hardware_inputs) {
            view.input->hardware.push_back(each.name);
            view.input->found = view.input->found || each.name == input.hardware;
        }
        if (input.output) {
            view.input->from +=
                ": " + output_name(engine_.plugins().outputs(input.output->device),
                                   input.output->number);
        }
    }
    if (column.kind == engine::TrackKind::return_track) {
        view.solo_safe = column.mixer.solo_safe;
    }
    for (const engine::Send& send : column.sends) {
        view.sends.push_back(
            {.to = send.to,
             .name = name(send.to),
             .level_db = send.level_db,
             .pre_fader = send.pre_fader,
             .modulation = modulation(engine::SendLevelDestination{column.id, send.to})});
    }
    return view;
}

std::string MixerModel::set_volume_db(std::size_t track, double volume_db, Gesture gesture)
{
    if (take_over(project_, engine_, engine::TrackVolumeDestination{id(track)},
                  volume_db)) {
        return {};
    }
    editor_.edit(
        played("Change Volume"), [&] { project_.set_track_volume(id(track), volume_db); }, gesture);
    return {};
}

std::string MixerModel::set_pan(std::size_t track, double pan, Gesture gesture)
{
    if (take_over(project_, engine_, engine::TrackPanDestination{id(track)},
                  pan)) {
        return {};
    }
    editor_.edit(
        played("Change Pan"), [&] { project_.set_track_pan(id(track), pan); }, gesture);
    return {};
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

void MixerModel::set_hardware_input(std::size_t track, const std::string& name)
{
    editor_.edit("Change Input", [&] { project_.set_hardware_input(id(track), name); });
}

void MixerModel::set_main_input(std::size_t track)
{
    editor_.edit("Change Input", [&] { project_.set_main_input(id(track)); });
}

void MixerModel::set_input_monitor(std::size_t track, engine::InputMonitor monitor)
{
    editor_.edit(played("Change Monitor"),
                 [&] { project_.set_input_monitor(id(track), monitor); });
}

void MixerModel::set_placed_as_heard(std::size_t track, bool as_heard)
{
    editor_.edit("Place Recordings", [&] { project_.set_placed_as_heard(id(track), as_heard); });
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

std::string MixerModel::set_mute(std::size_t track, bool mute)
{
    if (take_over(project_, engine_, engine::TrackMuteDestination{id(track)},
                  mute ? 1.0 : 0.0)) {
        return {};
    }
    editor_.edit(
        played(mute ? "Mute Track" : "Unmute Track"), [&] { project_.set_track_mute(id(track), mute); });
    return {};
}

std::string MixerModel::set_send_level(std::size_t track, engine::TrackId to, double level_db,
                                       Gesture gesture)
{
    if (take_over(project_, engine_, engine::SendLevelDestination{id(track), to},
                  level_db)) {
        return {};
    }
    editor_.edit(
        played("Change Send"), [&] { project_.set_send_level(id(track), to, level_db); }, gesture);
    return {};
}

void MixerModel::set_send_pre_fader(std::size_t track, engine::TrackId to, bool pre_fader)
{
    editor_.edit(
        pre_fader ? "Make Send Pre-Fader" : "Make Send Post-Fader",
        [&] { project_.set_send_pre_fader(id(track), to, pre_fader); });
}

void MixerModel::toggle_solo(std::size_t track, bool add)
{
    const engine::TrackId target = id(track);
    const bool solo = !project_.track(target).mixer.solo;
    editor_.edit(
        played(solo ? "Solo Track" : "Unsolo Track"),
        [&] { project_.set_track_solo(target, solo, !add); });
}

void MixerModel::toggle_solo_safe(std::size_t track)
{
    const engine::TrackId target = id(track);
    const bool safe = !project_.track(target).mixer.solo_safe;
    editor_.edit(
        safe ? "Make Return Solo Safe" : "Make Return Not Solo Safe",
        [&] { project_.set_solo_safe(target, safe); });
}

ControlModulation MixerModel::crossfader_modulation() const
{
    return control_modulation(project_, engine_, engine::CrossfaderDestination{});
}

void MixerModel::set_crossfader(double position, Gesture gesture)
{
    if (take_over(project_, engine_, engine::CrossfaderDestination{}, position)) {
        return;
    }
    editor_.edit(
        played("Move Crossfader"), [&] { project_.set_crossfader(position); }, gesture);
}

ControlModulation MixerModel::groove_amount_modulation() const
{
    return control_modulation(project_, engine_, engine::GrooveAmountDestination{});
}

ControlSpec MixerModel::groove_amount_control()
{
    return {.min = engine::groove_least_amount,
            .max = engine::groove_most_amount,
            .default_value = 1.0,
            .unit = "%",
            .decimals = 0,
            .share = true};
}

void MixerModel::set_groove_amount(double amount, Gesture gesture)
{
    if (take_over(project_, engine_, engine::GrooveAmountDestination{}, amount)) {
        return;
    }
    editor_.edit(
        played("Change Groove Amount"), [&] { project_.set_groove_amount(amount); }, gesture);
}

void MixerModel::set_crossfade_curve(engine::CrossfadeCurve curve)
{
    if (curve != project_.crossfader().curve) {
        editor_.edit(
            played("Change Crossfader Curve"), [&] { project_.set_crossfade_curve(curve); });
    }
}

void MixerModel::toggle_side(std::size_t track, engine::CrossfadeSide side)
{
    const engine::TrackId target = id(track);
    const engine::CrossfadeSide to = project_.track(target).mixer.side == side
                                         ? engine::CrossfadeSide::none
                                         : side;
    editor_.edit(
        played("Change Crossfader Side"), [&] { project_.set_crossfade_side(target, to); });
}

bool MixerModel::can_cue() const
{
    return engine_.connections().cue.has_value();
}

void MixerModel::toggle_cue(std::size_t track)
{
    const engine::TrackId target = id(track);
    engine_.set_cued(target, !engine_.is_cued(target));
}

double MixerModel::cue_volume_db() const
{
    return engine_.cue_output().volume_db();
}

void MixerModel::set_cue_volume_db(double volume_db)
{
    engine_.cue_output().set_volume_db(volume_db);
}

double MixerModel::cue_mix() const
{
    return engine_.cue_output().mix();
}

void MixerModel::set_cue_mix(double mix)
{
    engine_.cue_output().set_mix(mix);
}

ControlModulation MixerModel::main_volume_modulation() const
{
    return control_modulation(project_, engine_, engine::MainVolumeDestination{});
}

void MixerModel::set_main_volume_db(double volume_db, Gesture gesture)
{
    if (take_over(project_, engine_, engine::MainVolumeDestination{}, volume_db)) {
        return;
    }
    editor_.edit(
        played("Change Main Volume"), [&] { project_.set_main_volume(volume_db); }, gesture);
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
    sounding_.clear();
    const auto listen = [this](engine::TrackId track, const engine::LevelReading& level) {
        if (engine::level_to_db(std::max(level.peak_left, level.peak_right)) >= MeterModel::floor_db) {
            sounding_.push_back(track);
        }
    };
    for (std::size_t n = 0; n < track_meters_.size(); ++n) {
        const engine::LevelReading level = engine_.track_level(metered_[n]);
        track_meters_[n].update(level, seconds);
        listen(metered_[n], level);
    }
    const engine::LevelReading level = engine_.main_level();
    main_meter_.update(level, seconds);
    listen(engine::main_track, level);
}

bool MixerModel::sounds(engine::TrackId track) const
{
    return std::ranges::find(sounding_, track) != sounding_.end();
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

ControlSpec MixerModel::crossfader_control()
{
    return pan_control();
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
