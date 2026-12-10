// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/project.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/media.hpp>

#include "path_text.hpp"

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

} // namespace

Project::Project(std::filesystem::path folder, std::size_t scene_count)
    : folder_(std::move(folder)), scene_count_(scene_count)
{
}

const AudioTrack& Project::track(TrackId id) const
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
    const TrackId id{next_id_++};
    tracks_.push_back(
        AudioTrack{.id = id, .name = std::move(name), .slots = std::vector<Slot>(scene_count_)});
    return id;
}

const AudioClip& Project::import_audio_clip(TrackId track, std::size_t scene,
                                            const std::filesystem::path& file)
{
    Slot& target = slot(track, scene);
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
