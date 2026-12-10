// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/project.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/media.hpp>

#include "path_text.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace evenflow::engine {
namespace {

// The track with this id in `tracks`, const or not.
template <typename Tracks>
auto& find_track(Tracks& tracks, TrackId id)
{
    for (auto& track : tracks) {
        if (track.id == id) {
            return track;
        }
    }
    throw std::out_of_range("Project: no such track");
}

// Moves the element at `from` to position `to` (clamped to the last).
template <typename Items>
void move_within(Items& items, std::size_t from, std::size_t to)
{
    to = std::min(to, items.size() - 1);
    if (from < to) {
        std::rotate(items.begin() + static_cast<std::ptrdiff_t>(from),
                    items.begin() + static_cast<std::ptrdiff_t>(from) + 1,
                    items.begin() + static_cast<std::ptrdiff_t>(to) + 1);
    } else if (to < from) {
        std::rotate(items.begin() + static_cast<std::ptrdiff_t>(to),
                    items.begin() + static_cast<std::ptrdiff_t>(from),
                    items.begin() + static_cast<std::ptrdiff_t>(from) + 1);
    }
}

// The slot's clip; throws if it is empty.
AudioClip& filled(Slot& slot)
{
    if (!slot.clip) {
        throw std::invalid_argument("Project: the Slot holds no clip");
    }
    return *slot.clip;
}

void require_audio_track(const Track& track)
{
    if (!accepts_audio_clips(track.kind)) {
        throw IncompatibleSlot("Project: an audio clip cannot go on a MIDI Track");
    }
}

} // namespace

Project::Project(std::filesystem::path folder, std::size_t scene_count)
    : folder_(std::move(folder))
{
    for (std::size_t n = 0; n < scene_count; ++n) {
        scenes_.push_back(Scene{.id = SceneId{next_id_++}, .name = {}, .colour = std::nullopt});
    }
}

const Track& Project::track(TrackId id) const
{
    return find_track(tracks_, id);
}

void Project::set_time_signature(TimeSignature signature)
{
    if (!signature.valid()) {
        throw std::invalid_argument("Project: a time signature is 1 to 99 over 1, 2, 4, 8 or 16");
    }
    time_signature_ = signature;
}

TrackId Project::add_audio_track(std::string name)
{
    return add_track(TrackKind::audio, std::move(name));
}

TrackId Project::add_midi_track(std::string name)
{
    return add_track(TrackKind::midi, std::move(name));
}

TrackId Project::add_track(TrackKind kind, std::string name)
{
    const TrackId id{next_id_++};
    tracks_.push_back(Track{.id = id,
                            .kind = kind,
                            .name = std::move(name),
                            .colour = std::nullopt,
                            .slots = std::vector<Slot>(scenes_.size())});
    return id;
}

AudioClip Project::copy_of(const AudioClip& clip)
{
    AudioClip copy = clip;
    copy.id = ClipId{next_id_++};
    return copy;
}

void Project::remove_track(TrackId track)
{
    const auto& found = find_track(tracks_, track);
    tracks_.erase(tracks_.begin() + (&found - tracks_.data()));
}

TrackId Project::duplicate_track(TrackId track)
{
    // Copied first: adding to tracks_ may move the original.
    Track copy = find_track(tracks_, track);
    copy.id = TrackId{next_id_++};
    copy.name += " copy";
    for (Slot& slot : copy.slots) {
        if (slot.clip) {
            slot.clip = copy_of(*slot.clip);
        }
    }
    const TrackId id = copy.id;
    const auto position = &find_track(tracks_, track) - tracks_.data();
    tracks_.insert(tracks_.begin() + position + 1, std::move(copy));
    return id;
}

void Project::rename_track(TrackId track, std::string name)
{
    find_track(tracks_, track).name = std::move(name);
}

void Project::set_track_colour(TrackId track, std::optional<Colour> colour)
{
    find_track(tracks_, track).colour = colour;
}

void Project::move_track(TrackId track, std::size_t index)
{
    move_within(tracks_, static_cast<std::size_t>(&find_track(tracks_, track) - tracks_.data()),
                index);
}

Scene& Project::scene_at(std::size_t scene)
{
    if (scene >= scenes_.size()) {
        throw std::out_of_range("Project: no such Scene");
    }
    return scenes_[scene];
}

SceneId Project::add_scene(std::string name, std::size_t index)
{
    index = std::min(index, scenes_.size());
    const SceneId id{next_id_++};
    scenes_.insert(scenes_.begin() + static_cast<std::ptrdiff_t>(index),
                   Scene{.id = id, .name = std::move(name), .colour = std::nullopt});
    for (Track& track : tracks_) {
        track.slots.insert(track.slots.begin() + static_cast<std::ptrdiff_t>(index), Slot{});
    }
    return id;
}

void Project::remove_scene(std::size_t scene)
{
    (void)scene_at(scene);
    scenes_.erase(scenes_.begin() + static_cast<std::ptrdiff_t>(scene));
    for (Track& track : tracks_) {
        track.slots.erase(track.slots.begin() + static_cast<std::ptrdiff_t>(scene));
    }
}

SceneId Project::duplicate_scene(std::size_t scene)
{
    Scene copy = scene_at(scene);
    copy.id = SceneId{next_id_++};
    const SceneId id = copy.id;
    scenes_.insert(scenes_.begin() + static_cast<std::ptrdiff_t>(scene) + 1, std::move(copy));
    for (Track& track : tracks_) {
        Slot slot = track.slots[scene];
        if (slot.clip) {
            slot.clip = copy_of(*slot.clip);
        }
        track.slots.insert(track.slots.begin() + static_cast<std::ptrdiff_t>(scene) + 1,
                           std::move(slot));
    }
    return id;
}

void Project::rename_scene(std::size_t scene, std::string name)
{
    scene_at(scene).name = std::move(name);
}

void Project::set_scene_colour(std::size_t scene, std::optional<Colour> colour)
{
    scene_at(scene).colour = colour;
}

void Project::move_scene(std::size_t scene, std::size_t index)
{
    (void)scene_at(scene);
    move_within(scenes_, scene, index);
    for (Track& track : tracks_) {
        move_within(track.slots, scene, index);
    }
}

void Project::rename_clip(TrackId track, std::size_t scene, std::string name)
{
    filled(slot(track, scene)).name = std::move(name);
}

void Project::set_clip_colour(TrackId track, std::size_t scene, std::optional<Colour> colour)
{
    filled(slot(track, scene)).colour = colour;
}

void Project::move_clip(TrackId from_track, std::size_t from_scene, TrackId to_track,
                        std::size_t to_scene)
{
    Slot& from = slot(from_track, from_scene);
    Slot& to = slot(to_track, to_scene);
    (void)filled(from);
    require_audio_track(find_track(tracks_, to_track));
    if (&from != &to) {
        to.clip = std::move(from.clip);
        from.clip.reset();
    }
}

const AudioClip& Project::copy_clip(TrackId from_track, std::size_t from_scene, TrackId to_track,
                                    std::size_t to_scene)
{
    const AudioClip& source = filled(slot(from_track, from_scene));
    Slot& to = slot(to_track, to_scene);
    require_audio_track(find_track(tracks_, to_track));
    AudioClip copy = copy_of(source);
    to.clip = std::move(copy);
    return *to.clip;
}

std::optional<std::size_t> Project::duplicate_clip(TrackId track, std::size_t scene)
{
    const AudioClip& source = filled(slot(track, scene));
    auto& slots = find_track(tracks_, track).slots;
    for (std::size_t below = scene + 1; below < slots.size(); ++below) {
        if (!slots[below].clip) {
            slots[below].clip = copy_of(source);
            return below;
        }
    }
    return std::nullopt;
}

const AudioClip& Project::import_audio_clip(TrackId track, std::size_t scene,
                                            const std::filesystem::path& file)
{
    Slot& target = slot(track, scene);
    require_audio_track(find_track(tracks_, track));
    // Read first, so a file that is not audio is never copied in.
    auto audio = std::make_shared<const AudioData>(read_audio_file(file));
    std::filesystem::path stored = copy_into_project(file, folder_);
    if (auto shared = loaded(stored)) {
        audio = std::move(shared);
    }
    target.clip = AudioClip{.id = ClipId{next_id_++},
                            .name = utf8(file.stem()),
                            .file = std::move(stored),
                            .audio = std::move(audio)};
    return *target.clip;
}

void Project::set_clip_launch_quantization(TrackId track, std::size_t scene,
                                           std::optional<LaunchQuantization> quantization)
{
    auto& clip = slot(track, scene).clip;
    if (!clip) {
        throw std::invalid_argument("Project: the Slot holds no clip");
    }
    clip->launch_quantization = quantization;
}

void Project::remove_clip(TrackId track, std::size_t scene)
{
    slot(track, scene).clip.reset();
}

Slot& Project::slot(TrackId track, std::size_t scene)
{
    auto& slots = find_track(tracks_, track).slots;
    if (scene >= slots.size()) {
        throw std::out_of_range("Project: no such Scene");
    }
    return slots[scene];
}

std::shared_ptr<const AudioData> Project::loaded(const std::filesystem::path& file) const
{
    for (const auto& track : tracks_) {
        for (const auto& slot : track.slots) {
            if (slot.clip && slot.clip->file == file) {
                return slot.clip->audio;
            }
        }
    }
    return nullptr;
}

} // namespace evenflow::engine
