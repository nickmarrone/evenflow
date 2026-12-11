// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grid_model.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/midi_file.hpp>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <stdexcept>

namespace evenflow::app {

namespace {

using engine::LaunchQuantization;
using engine::QuantizationGrid;

constexpr QuantizationGrid quantization_grids[] = {
    QuantizationGrid::eight_bars,   QuantizationGrid::four_bars,
    QuantizationGrid::two_bars,     QuantizationGrid::one_bar,
    QuantizationGrid::half_note,    QuantizationGrid::quarter_note,
    QuantizationGrid::eighth_note,  QuantizationGrid::sixteenth_note,
    QuantizationGrid::thirty_second_note,
};

} // namespace

std::vector<LaunchQuantization> launch_quantization_choices()
{
    std::vector<LaunchQuantization> choices{LaunchQuantization::none()};
    for (const bool triplet : {false, true}) {
        for (const QuantizationGrid grid : quantization_grids) {
            choices.push_back({.grid = grid, .triplet = triplet});
        }
    }
    return choices;
}

std::string launch_quantization_name(LaunchQuantization quantization)
{
    std::string name;
    switch (quantization.grid) {
    case QuantizationGrid::none: return "None";
    case QuantizationGrid::eight_bars: name = "8 bars"; break;
    case QuantizationGrid::four_bars: name = "4 bars"; break;
    case QuantizationGrid::two_bars: name = "2 bars"; break;
    case QuantizationGrid::one_bar: name = "1 bar"; break;
    case QuantizationGrid::half_note: name = "1/2"; break;
    case QuantizationGrid::quarter_note: name = "1/4"; break;
    case QuantizationGrid::eighth_note: name = "1/8"; break;
    case QuantizationGrid::sixteenth_note: name = "1/16"; break;
    case QuantizationGrid::thirty_second_note: name = "1/32"; break;
    }
    return quantization.triplet ? name + " triplet" : name;
}

GridModel::GridModel(engine::Project& project, engine::Engine& engine)
    : project_(project), engine_(engine)
{
}

std::string GridModel::track_name(std::size_t track) const
{
    return project_.tracks().at(track).name;
}

bool GridModel::is_midi_track(std::size_t track) const
{
    return project_.tracks().at(track).kind == engine::TrackKind::midi;
}

GridModel::SlotView GridModel::slot(std::size_t track, std::size_t scene) const
{
    const engine::Track& column = project_.tracks().at(track);
    if (const auto& midi = column.slots.at(scene).midi_clip) {
        SlotView view{.filled = true, .name = midi->name};
        const engine::TrackPlayback playback = engine_.playback(column.id);
        view.pending = playback.pending == midi->id;
        if (playback.clip == midi->id) {
            view.playing = true;
            // Through the part that plays (MID-10), in ticks.
            const engine::Tick last = midi->loop && midi->loop_end() > midi->loop_begin()
                                          ? midi->loop_end()
                                          : midi->region_end();
            const auto position = static_cast<engine::Tick>(playback.position);
            view.progress = last > midi->start
                                ? std::clamp(static_cast<double>(position - midi->start)
                                                 / static_cast<double>(last - midi->start),
                                             0.0, 1.0)
                                : 1.0;
        }
        return view;
    }
    const auto& clip = column.slots.at(scene).clip;
    if (!clip) {
        return {};
    }
    SlotView view{.filled = true, .name = clip->name};
    const engine::TrackPlayback playback = engine_.playback(column.id);
    view.pending = playback.pending == clip->id;
    if (playback.clip == clip->id) {
        view.playing = true;
        const auto frames = clip->audio->frames();
        // Through the part that plays (AUD-40); the position is a fraction
        // of the whole file, whatever rate it was played at.
        const double whole = frames == 0 ? 1.0
                                         : static_cast<double>(playback.position)
                                               / static_cast<double>(frames);
        double first = frames == 0 ? 0.0
                                   : static_cast<double>(clip->start) / static_cast<double>(frames);
        double last = frames == 0 ? 1.0
                                  : static_cast<double>(clip->region_end())
                                        / static_cast<double>(frames);
        if (clip->stretch && !clip->anchors.empty() && frames != 0) {
            // A stretched clip's region is in ticks (AUD-11): where its ends
            // fall in the file, through the Anchors.
            const engine::AnchorMap map(
                clip->anchors, 1.0,
                engine::frames_per_tick(clip->audio->sample_rate(), clip->source_tempo));
            std::size_t hint = 0;
            first = map.frame_at(static_cast<double>(clip->start_tick), hint)
                    / static_cast<double>(frames);
            last = map.frame_at(static_cast<double>(clip->region_end_tick()), hint)
                   / static_cast<double>(frames);
        }
        view.progress = last > first ? std::clamp((whole - first) / (last - first), 0.0, 1.0) : 1.0;
    }
    return view;
}

std::string GridModel::import_file(std::size_t track, std::size_t scene,
                                   const std::filesystem::path& file)
{
    try {
        const engine::Track& column = project_.tracks().at(track);
        if (column.kind == engine::TrackKind::midi) {
            (void)project_.import_midi_file(column.id, scene, file);
        } else {
            (void)project_.import_audio_clip(column.id, scene, file, true);
        }
    } catch (const engine::MidiFileError& error) {
        return error.what();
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

std::string GridModel::create_midi_clip(std::size_t track, std::size_t scene)
{
    try {
        (void)project_.create_midi_clip(track_id(track), scene);
    } catch (const engine::IncompatibleSlot&) {
        return "A MIDI clip can only go on a MIDI Track.";
    }
    engine_.update(project_);
    return {};
}

std::string GridModel::set_midi_output(std::size_t track,
                                       std::optional<engine::MidiOutputTarget> output)
{
    try {
        project_.set_track_midi_output(track_id(track), std::move(output));
    } catch (const engine::IncompatibleSlot&) {
        return "Only a MIDI Track has a MIDI output.";
    } catch (const std::invalid_argument& error) {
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

engine::TrackId GridModel::track_id(std::size_t track) const
{
    return project_.tracks().at(track).id;
}

void GridModel::add_audio_track(const std::string& name)
{
    (void)project_.add_audio_track(name);
    engine_.update(project_);
}

void GridModel::add_midi_track(const std::string& name)
{
    (void)project_.add_midi_track(name);
    engine_.update(project_);
}

void GridModel::remove_track(std::size_t track)
{
    project_.remove_track(track_id(track));
    engine_.update(project_);
}

void GridModel::duplicate_track(std::size_t track)
{
    (void)project_.duplicate_track(track_id(track));
    engine_.update(project_);
}

void GridModel::rename_track(std::size_t track, const std::string& name)
{
    project_.rename_track(track_id(track), name);
    engine_.update(project_);
}

void GridModel::set_track_colour(std::size_t track, std::optional<engine::Colour> colour)
{
    project_.set_track_colour(track_id(track), colour);
    engine_.update(project_);
}

void GridModel::move_track(std::size_t track, std::size_t to)
{
    project_.move_track(track_id(track), to);
    engine_.update(project_);
}

void GridModel::add_scene(const std::string& name)
{
    (void)project_.add_scene(name);
    engine_.update(project_);
}

void GridModel::remove_scene(std::size_t scene)
{
    project_.remove_scene(scene);
    engine_.update(project_);
}

void GridModel::duplicate_scene(std::size_t scene)
{
    (void)project_.duplicate_scene(scene);
    engine_.update(project_);
}

void GridModel::rename_scene(std::size_t scene, const std::string& name)
{
    project_.rename_scene(scene, name);
    engine_.update(project_);
}

void GridModel::set_scene_colour(std::size_t scene, std::optional<engine::Colour> colour)
{
    project_.set_scene_colour(scene, colour);
    engine_.update(project_);
}

std::string GridModel::scene_name(std::size_t scene) const
{
    return project_.scenes().at(scene).name;
}

void GridModel::move_scene(std::size_t scene, std::size_t to)
{
    project_.move_scene(scene, to);
    engine_.update(project_);
}

void GridModel::rename_clip(std::size_t track, std::size_t scene, const std::string& name)
{
    if (project_.tracks().at(track).slots.at(scene).midi_clip) {
        project_.set_midi_clip_name(track_id(track), scene, name);
    } else {
        project_.set_clip_name(track_id(track), scene, name);
    }
    engine_.update(project_);
}

void GridModel::set_clip_colour(std::size_t track, std::size_t scene,
                                std::optional<engine::Colour> colour)
{
    if (project_.tracks().at(track).slots.at(scene).midi_clip) {
        project_.set_midi_clip_colour(track_id(track), scene, colour);
    } else {
        project_.set_clip_colour(track_id(track), scene, colour);
    }
    engine_.update(project_);
}

void GridModel::duplicate_clip(std::size_t track, std::size_t scene)
{
    (void)project_.duplicate_clip(track_id(track), scene);
    engine_.update(project_);
}

std::string GridModel::move_clip(std::size_t from_track, std::size_t from_scene,
                                 std::size_t to_track, std::size_t to_scene)
{
    try {
        project_.move_clip(track_id(from_track), from_scene, track_id(to_track), to_scene);
    } catch (const engine::IncompatibleSlot&) {
        return project_.tracks().at(from_track).slots.at(from_scene).midi_clip
                   ? "A MIDI clip cannot go on an Audio Track."
                   : "An audio clip cannot go on a MIDI Track.";
    }
    engine_.update(project_);
    return {};
}

std::string GridModel::copy_clip(std::size_t from_track, std::size_t from_scene,
                                 std::size_t to_track, std::size_t to_scene)
{
    const bool midi = project_.tracks().at(from_track).slots.at(from_scene).midi_clip.has_value();
    try {
        if (midi) {
            (void)project_.copy_midi_clip(track_id(from_track), from_scene, track_id(to_track),
                                          to_scene);
        } else {
            (void)project_.copy_clip(track_id(from_track), from_scene, track_id(to_track),
                                     to_scene);
        }
    } catch (const engine::IncompatibleSlot&) {
        return midi ? "A MIDI clip cannot go on an Audio Track."
                    : "An audio clip cannot go on a MIDI Track.";
    }
    engine_.update(project_);
    return {};
}

void GridModel::launch(std::size_t track, std::size_t scene)
{
    const engine::Track& column = project_.tracks().at(track);
    if (const auto& clip = column.slots.at(scene).clip) {
        (void)engine_.launch_clip(column.id, clip->id);
    } else if (const auto& midi = column.slots.at(scene).midi_clip) {
        (void)engine_.launch_clip(column.id, midi->id);
    }
}

void GridModel::launch_scene(std::size_t scene)
{
    (void)engine_.launch_scene(project_.scenes().at(scene).id);
}

std::string GridModel::scene_label(std::size_t scene) const
{
    const std::string& name = project_.scenes().at(scene).name;
    const std::string number = std::to_string(scene + 1);
    return name.empty() ? number : number + "  " + name;
}

void GridModel::stop(std::size_t track)
{
    (void)engine_.stop_track(project_.tracks().at(track).id);
}

void GridModel::set_launch_quantization(engine::LaunchQuantization quantization)
{
    project_.set_launch_quantization(quantization);
    engine_.update(project_);
}

std::optional<engine::LaunchQuantization>
GridModel::clip_launch_quantization(std::size_t track, std::size_t scene) const
{
    const auto& slot = project_.tracks().at(track).slots.at(scene);
    if (slot.midi_clip) {
        return slot.midi_clip->launch_quantization;
    }
    if (!slot.clip) {
        throw std::invalid_argument("GridModel: the Slot holds no clip");
    }
    return slot.clip->launch_quantization;
}

void GridModel::set_clip_launch_quantization(
    std::size_t track, std::size_t scene, std::optional<engine::LaunchQuantization> quantization)
{
    if (project_.tracks().at(track).slots.at(scene).midi_clip) {
        project_.set_midi_clip_launch_quantization(track_id(track), scene, quantization);
    } else {
        project_.set_clip_launch_quantization(track_id(track), scene, quantization);
    }
    engine_.update(project_);
}

} // namespace evenflow::app
