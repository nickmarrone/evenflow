// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/project.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/media.hpp>

#include "path_text.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <string>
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

// A volume the Project accepts: at most +6 dB (MIX-1), and not NaN.
double checked_volume(double volume_db)
{
    if (std::isnan(volume_db)) {
        throw std::invalid_argument("Project: a volume is a number of decibels");
    }
    return std::min(volume_db, MixerStrip::max_volume_db);
}

} // namespace

Project::Project(std::filesystem::path folder, std::size_t scene_count, MediaServices services)
    : folder_(std::move(folder)), scene_count_(scene_count), services_(std::move(services))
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

void Project::set_track_volume(TrackId track, double volume_db)
{
    auto& strip = find_track(tracks_, track).mixer;
    strip.volume_db = checked_volume(volume_db);
}

void Project::set_track_pan(TrackId track, double pan)
{
    if (std::isnan(pan)) {
        throw std::invalid_argument("Project: a pan is a number from -1 to +1");
    }
    find_track(tracks_, track).mixer.pan =
        std::clamp(pan, MixerStrip::min_pan, MixerStrip::max_pan);
}

void Project::set_track_mute(TrackId track, bool mute)
{
    find_track(tracks_, track).mixer.mute = mute;
}

void Project::set_track_solo(TrackId track, bool solo, bool exclusive)
{
    // Looked up first, so an unknown track changes nothing.
    AudioTrack& target = find_track(tracks_, track);
    if (solo && exclusive) {
        for (AudioTrack& other : tracks_) {
            other.mixer.solo = false;
        }
    }
    target.mixer.solo = solo;
}

bool Project::any_solo() const noexcept
{
    return std::any_of(tracks_.begin(), tracks_.end(),
                       [](const AudioTrack& track) { return track.mixer.solo; });
}

void Project::set_main_volume(double volume_db)
{
    main_volume_db_ = checked_volume(volume_db);
}

void Project::take_mixer_from(const Project& other) noexcept
{
    for (AudioTrack& track : tracks_) {
        for (const AudioTrack& source : other.tracks_) {
            if (source.id == track.id) {
                track.mixer = source.mixer;
                break;
            }
        }
    }
    main_volume_db_ = other.main_volume_db_;
}

TrackId Project::add_audio_track(std::string name)
{
    const TrackId id{next_id_++};
    tracks_.push_back(
        AudioTrack{.id = id,
                   .name = std::move(name),
                   .slots = std::vector<Slot>(scene_count_),
                   .mixer = {}});
    return id;
}

const AudioClip& Project::import_audio_clip(TrackId track, std::size_t scene,
                                            const std::filesystem::path& file)
{
    Slot& target = slot(track, scene);
    // Read first, so a file that is not audio is never copied in.
    if (!services_.cache) {
        services_.cache = std::make_shared<DecodeCache>(DecodeCache::default_folder());
    }
    auto audio = std::make_shared<const AudioData>(services_.cache->load(file));
    std::filesystem::path stored = copy_into_project(file, folder_);
    std::shared_ptr<const WaveformOverview> overview;
    if (const AudioClip* shared = loaded(stored)) {
        audio = shared->audio;
        overview = shared->overview;
    } else {
        overview = start_overview(folder_ / stored, audio);
    }
    target.clip = AudioClip{.id = ClipId{next_id_++},
                            .name = utf8(file.stem()),
                            .file = std::move(stored),
                            .audio = std::move(audio),
                            .overview = std::move(overview)};
    return *target.clip;
}

AudioClip& Project::clip_in(TrackId track, std::size_t scene)
{
    auto& clip = slot(track, scene).clip;
    if (!clip) {
        throw std::invalid_argument("Project: the Slot holds no clip");
    }
    return *clip;
}

void Project::set_clip_launch_quantization(TrackId track, std::size_t scene,
                                           std::optional<LaunchQuantization> quantization)
{
    clip_in(track, scene).launch_quantization = quantization;
}

void Project::set_clip_region(TrackId track, std::size_t scene, std::size_t start,
                              std::optional<std::size_t> end)
{
    AudioClip& clip = clip_in(track, scene);
    const std::size_t frames = clip.audio ? clip.audio->frames() : 0;
    if (end.value_or(frames) > frames || start >= end.value_or(frames)) {
        throw std::invalid_argument(
            "Project: a clip's start must be before its end, and its end within the file");
    }
    clip.start = start;
    clip.end = end;
}

void Project::set_clip_gain_db(TrackId track, std::size_t scene, double gain_db)
{
    AudioClip& clip = clip_in(track, scene);
    // NaN fails the first test; -infinity (silence) is allowed.
    if (!(gain_db <= AudioClip::max_gain_db)) {
        throw std::invalid_argument("Project: a clip's gain is at most +24 dB");
    }
    clip.gain_db = gain_db;
}

void Project::set_clip_declick(TrackId track, std::size_t scene, bool declick)
{
    clip_in(track, scene).declick = declick;
}

void Project::set_clip_active(TrackId track, std::size_t scene, bool active)
{
    clip_in(track, scene).active = active;
}

void Project::set_clip_name(TrackId track, std::size_t scene, std::string name)
{
    clip_in(track, scene).name = std::move(name);
}

void Project::set_clip_colour(TrackId track, std::size_t scene, std::optional<Colour> colour)
{
    clip_in(track, scene).colour = colour;
}

void Project::set_clip_time_signature(TrackId track, std::size_t scene,
                                      std::optional<TimeSignature> signature)
{
    if (signature && !signature->valid()) {
        throw std::invalid_argument("Project: a time signature is 1 to 99 over 1, 2, 4, 8 or 16");
    }
    clip_in(track, scene).time_signature = signature;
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

const AudioClip* Project::loaded(const std::filesystem::path& file) const
{
    for (const auto& track : tracks_) {
        for (const auto& slot : track.slots) {
            if (slot.clip && slot.clip->file == file) {
                return &*slot.clip;
            }
        }
    }
    return nullptr;
}

std::shared_ptr<const WaveformOverview>
Project::start_overview(const std::filesystem::path& stored, const std::shared_ptr<const AudioData>& audio)
{
    if (!services_.worker) {
        services_.worker = std::make_shared<BackgroundWorker>();
    }
    auto overview = std::make_shared<WaveformOverview>(audio->channel_count(), audio->frames());
    // The task holds what it needs, so it is safe whatever happens to the
    // Project meanwhile; it reads the copy in the Project folder's media
    // folder, never the original.
    services_.worker->post([cache = services_.cache, overview, weak = std::weak_ptr<const AudioData>(audio),
                            stored] {
        // The task does not keep the audio alive: a clip removed before the
        // task starts is simply skipped.
        try {
            const std::string hash = DecodeCache::content_hash(stored);
            if (cache->load_overview(hash, *overview)) {
                return;
            }
            if (const auto strong = weak.lock()) {
                overview->compute(*strong);
            }
            cache->store_overview(hash, *overview);
        } catch (const std::exception&) {
            // The hash could not be made: compute without the cache.
            if (const auto strong = weak.lock()) {
                overview->compute(*strong);
            }
        }
    });
    return overview;
}

} // namespace evenflow::engine
