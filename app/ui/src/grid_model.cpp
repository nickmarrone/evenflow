// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grid_model.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/midi_file.hpp>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <utility>

namespace evenflow::app {

namespace {

using engine::LaunchQuantization;
using engine::QuantizationGrid;

// A path as UTF-8 text, for messages.
std::string path_text(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

constexpr QuantizationGrid quantization_grids[] = {
    QuantizationGrid::eight_bars,   QuantizationGrid::four_bars,
    QuantizationGrid::two_bars,     QuantizationGrid::one_bar,
    QuantizationGrid::half_note,    QuantizationGrid::quarter_note,
    QuantizationGrid::eighth_note,  QuantizationGrid::sixteenth_note,
    QuantizationGrid::thirty_second_note,
};

} // namespace

const std::vector<NamedColour>& colour_choices()
{
    static const std::vector<NamedColour> choices{
        {"Red", {220, 60, 60}},    {"Orange", {235, 140, 40}}, {"Yellow", {220, 200, 50}},
        {"Green", {70, 170, 80}},  {"Teal", {50, 170, 170}},   {"Blue", {70, 110, 210}},
        {"Purple", {140, 90, 200}}, {"Pink", {220, 100, 160}}, {"Grey", {130, 130, 130}},
    };
    return choices;
}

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

GridModel::GridModel(engine::Project& project, engine::Engine& engine, UndoHistory* history)
    : project_(project), engine_(engine), history_(history)
{
}

void GridModel::commit(std::string name)
{
    engine_.update(project_);
    if (history_ != nullptr) {
        history_->record(std::move(name));
    }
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
        SlotView view{.filled = true,
                      .name = midi->name,
                      .colour = midi->colour ? midi->colour : column.colour};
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
    SlotView view{.filled = true,
                  .name = clip->name,
                  .colour = clip->colour ? clip->colour : column.colour};
    const engine::TrackPlayback playback = engine_.playback(column.id);
    view.pending = playback.pending == clip->id;
    if (clip->offline()) {
        view.offline = true;
        view.offline_file = clip->file;
        view.offline_reason = clip->fault ? clip->fault->message
                                          : "\"" + path_text(clip->file) + "\" is offline";
        // It plays silence: playing, at the start, until the engine stops it.
        view.playing = playback.clip == clip->id;
        return view;
    }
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
            (void)project_.import_audio_clip(
                column.id, scene, file, true,
                reference_media_in_place_ ? engine::MediaStorage::reference
                                          : engine::MediaStorage::copy);
            project_.set_clip_stretch_mode(column.id, scene, default_stretch_mode_);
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
    commit("Import File");
    return {};
}

std::string GridModel::collect_media(std::size_t* collected)
{
    if (collected != nullptr) {
        *collected = 0;
    }
    std::size_t count = 0;
    try {
        count = project_.collect_media();
    } catch (const std::filesystem::filesystem_error& error) {
        return std::string("The files could not be collected into the Project: ")
               + error.code().message();
    } catch (const std::exception& error) {
        return error.what();
    }
    if (collected != nullptr) {
        *collected = count;
    }
    if (count > 0) {
        commit("Collect Media");
    }
    return {};
}

std::string GridModel::relink_media(const std::vector<MediaLink>& links, std::size_t* relinked)
{
    if (relinked != nullptr) {
        *relinked = 0;
    }
    std::string messages;
    std::size_t count = 0;
    const auto refuse = [&messages](const std::filesystem::path& file, const std::string& why) {
        if (!messages.empty()) {
            messages += '\n';
        }
        messages += "Could not link \"" + path_text(file.filename()) + "\": " + why;
    };
    for (const MediaLink& link : links) {
        try {
            count += project_.relink_media(link.missing, link.file,
                                           reference_media_in_place_
                                               ? engine::MediaStorage::reference
                                               : engine::MediaStorage::copy);
        } catch (const engine::AudioFileError& error) {
            refuse(link.missing, error.what());
        } catch (const std::filesystem::filesystem_error& error) {
            refuse(link.missing, error.code().message());
        } catch (const std::exception& error) {
            refuse(link.missing, error.what());
        }
    }
    if (relinked != nullptr) {
        *relinked = count;
    }
    if (count > 0) {
        commit("Relink Media");
    }
    return messages;
}

std::string GridModel::create_midi_clip(std::size_t track, std::size_t scene)
{
    try {
        (void)project_.create_midi_clip(track_id(track), scene);
    } catch (const engine::IncompatibleSlot&) {
        return "A MIDI clip can only go on a MIDI Track.";
    }
    commit("Create MIDI Clip");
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
    commit("Change MIDI Output");
    return {};
}

void GridModel::remove_clip(std::size_t track, std::size_t scene)
{
    project_.remove_clip(project_.tracks().at(track).id, scene);
    commit("Delete Clip");
}

engine::TrackId GridModel::track_id(std::size_t track) const
{
    return project_.tracks().at(track).id;
}

engine::SceneId GridModel::scene_id(std::size_t scene) const
{
    return project_.scenes().at(scene).id;
}

std::vector<engine::TrackId> GridModel::track_ids() const
{
    std::vector<engine::TrackId> ids;
    ids.reserve(project_.tracks().size());
    for (const engine::Track& track : project_.tracks()) {
        ids.push_back(track.id);
    }
    return ids;
}

std::vector<engine::SceneId> GridModel::scene_ids() const
{
    std::vector<engine::SceneId> ids;
    ids.reserve(project_.scenes().size());
    for (const engine::Scene& scene : project_.scenes()) {
        ids.push_back(scene.id);
    }
    return ids;
}

std::optional<std::size_t> GridModel::track_position(engine::TrackId track) const
{
    const auto& tracks = project_.tracks();
    const auto found = std::ranges::find(tracks, track, &engine::Track::id);
    if (found == tracks.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - tracks.begin());
}

std::optional<std::size_t> GridModel::scene_position(engine::SceneId scene) const
{
    const auto& scenes = project_.scenes();
    const auto found = std::ranges::find(scenes, scene, &engine::Scene::id);
    if (found == scenes.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - scenes.begin());
}

std::optional<engine::Colour> GridModel::track_colour(std::size_t track) const
{
    return project_.tracks().at(track).colour;
}

std::optional<engine::Colour> GridModel::scene_colour(std::size_t scene) const
{
    return project_.scenes().at(scene).colour;
}

std::string GridModel::unused_track_name(const std::string& prefix) const
{
    for (std::size_t number = 1;; ++number) {
        std::string name = prefix + " " + std::to_string(number);
        const auto& tracks = project_.tracks();
        if (std::ranges::none_of(tracks, [&](const engine::Track& t) { return t.name == name; })) {
            return name;
        }
    }
}

std::size_t GridModel::add_audio_track(const std::string& name)
{
    (void)project_.add_audio_track(name.empty() ? unused_track_name("Audio") : name);
    commit("Add Audio Track");
    return project_.tracks().size() - 1;
}

std::size_t GridModel::add_midi_track(const std::string& name)
{
    (void)project_.add_midi_track(name.empty() ? unused_track_name("MIDI") : name);
    commit("Add MIDI Track");
    return project_.tracks().size() - 1;
}

void GridModel::remove_track(std::size_t track)
{
    project_.remove_track(track_id(track));
    commit("Delete Track");
}

std::size_t GridModel::duplicate_track(std::size_t track)
{
    const engine::TrackId copy = project_.duplicate_track(track_id(track));
    commit("Duplicate Track");
    return track_position(copy).value_or(track);
}

void GridModel::rename_track(std::size_t track, const std::string& name)
{
    project_.rename_track(track_id(track), name);
    commit("Rename Track");
}

void GridModel::set_track_colour(std::size_t track, std::optional<engine::Colour> colour)
{
    project_.set_track_colour(track_id(track), colour);
    commit("Change Track Colour");
}

void GridModel::move_track(std::size_t track, std::size_t to)
{
    project_.move_track(track_id(track), to);
    commit("Move Track");
}

std::size_t GridModel::add_scene(const std::string& name)
{
    (void)project_.add_scene(name);
    commit("Add Scene");
    return project_.scene_count() - 1;
}

void GridModel::remove_scene(std::size_t scene)
{
    project_.remove_scene(scene);
    commit("Delete Scene");
}

std::size_t GridModel::duplicate_scene(std::size_t scene)
{
    const engine::SceneId copy = project_.duplicate_scene(scene);
    commit("Duplicate Scene");
    return scene_position(copy).value_or(scene);
}

void GridModel::rename_scene(std::size_t scene, const std::string& name)
{
    project_.rename_scene(scene, name);
    commit("Rename Scene");
}

void GridModel::set_scene_colour(std::size_t scene, std::optional<engine::Colour> colour)
{
    project_.set_scene_colour(scene, colour);
    commit("Change Scene Colour");
}

std::string GridModel::scene_name(std::size_t scene) const
{
    return project_.scenes().at(scene).name;
}

void GridModel::move_scene(std::size_t scene, std::size_t to)
{
    project_.move_scene(scene, to);
    commit("Move Scene");
}

void GridModel::rename_clip(std::size_t track, std::size_t scene, const std::string& name)
{
    if (project_.tracks().at(track).slots.at(scene).midi_clip) {
        project_.set_midi_clip_name(track_id(track), scene, name);
    } else {
        project_.set_clip_name(track_id(track), scene, name);
    }
    commit("Rename Clip");
}

void GridModel::set_clip_colour(std::size_t track, std::size_t scene,
                                std::optional<engine::Colour> colour)
{
    if (project_.tracks().at(track).slots.at(scene).midi_clip) {
        project_.set_midi_clip_colour(track_id(track), scene, colour);
    } else {
        project_.set_clip_colour(track_id(track), scene, colour);
    }
    commit("Change Clip Colour");
}

std::optional<std::size_t> GridModel::duplicate_clip(std::size_t track, std::size_t scene)
{
    const auto copy = project_.duplicate_clip(track_id(track), scene);
    if (copy) {
        commit("Duplicate Clip");
    }
    return copy;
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
    commit("Move Clip");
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
    commit("Copy Clip");
    return {};
}

void GridModel::select_track(std::size_t track)
{
    selected_track_ = track_id(track);
    target_ = Target::track;
}

void GridModel::select_scene(std::size_t scene)
{
    selected_scene_ = scene_id(scene);
    target_ = Target::scene;
}

void GridModel::select_slot(std::size_t track, std::size_t scene)
{
    selected_track_ = track_id(track);
    selected_scene_ = scene_id(scene);
    target_ = Target::slot;
}

void GridModel::clear_selection() noexcept
{
    target_ = Target::none;
}

GridModel::Selection GridModel::selection() const
{
    const auto track = track_position(selected_track_);
    const auto scene = scene_position(selected_scene_);
    switch (target_) {
    case Target::track:
        if (track) {
            return {Selection::Kind::track, *track, 0};
        }
        break;
    case Target::scene:
        if (scene) {
            return {Selection::Kind::scene, 0, *scene};
        }
        break;
    case Target::slot:
        if (track && scene) {
            return {slot(*track, *scene).filled ? Selection::Kind::clip
                                                : Selection::Kind::empty_slot,
                    *track, *scene};
        }
        break;
    case Target::none:
        break;
    }
    return {};
}

bool GridModel::delete_selection()
{
    const Selection selected = selection();
    switch (selected.kind) {
    case Selection::Kind::track:
        remove_track(selected.track);
        break;
    case Selection::Kind::scene:
        remove_scene(selected.scene);
        break;
    case Selection::Kind::clip:
        remove_clip(selected.track, selected.scene);
        return true; // the Slot stays selected
    case Selection::Kind::empty_slot:
    case Selection::Kind::none:
        return false;
    }
    target_ = Target::none;
    return true;
}

bool GridModel::duplicate_selection()
{
    const Selection selected = selection();
    switch (selected.kind) {
    case Selection::Kind::track:
        select_track(duplicate_track(selected.track));
        return true;
    case Selection::Kind::scene:
        select_scene(duplicate_scene(selected.scene));
        return true;
    case Selection::Kind::clip: {
        const auto copy = duplicate_clip(selected.track, selected.scene);
        if (!copy) {
            return false;
        }
        select_slot(selected.track, *copy);
        return true;
    }
    case Selection::Kind::empty_slot:
    case Selection::Kind::none:
        return false;
    }
    return false;
}

bool GridModel::launch_selection()
{
    const Selection selected = selection();
    if (selected.kind == Selection::Kind::scene) {
        launch_scene(selected.scene);
        return true;
    }
    if (selected.kind == Selection::Kind::clip) {
        launch(selected.track, selected.scene);
        return true;
    }
    return false;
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
    commit("Change Launch Quantization");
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
    commit("Change Clip Launch Quantization");
}

} // namespace evenflow::app
