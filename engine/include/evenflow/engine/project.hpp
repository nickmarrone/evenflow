// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/waveform_overview.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::engine {

// Stable identities for tracks and clips. They never change while the
// Project is open, whatever moves, so the engine can follow a playing clip
// through edits.
enum class TrackId : std::uint64_t {};
enum class ClipId : std::uint64_t {};

// A clip of audio in a Slot.
struct AudioClip {
    ClipId id{};
    // The file's name without its extension (AUD-45).
    std::string name;
    // The media file, relative to the Project folder (PRJ-4).
    std::filesystem::path file;
    // The file's audio, held in memory so a launch never waits for the disk
    // (GRID-20). Clips of the same media file share it.
    std::shared_ptr<const AudioData> audio;
    // The waveform overview of the audio, filled in by a background thread
    // after the import (AUD-4): the clip plays before it is complete. Shared
    // with the clips that share the audio.
    std::shared_ptr<const WaveformOverview> overview;
    // The clip's own launch quantization (TR-11); empty for Global, the
    // default, which follows the Project's.
    std::optional<LaunchQuantization> launch_quantization{};
};

// What the Project uses to read and analyse media. Both are optional; tests
// and the application pass their own.
struct MediaServices {
    // Where decoded audio and overviews are cached (AUD-3); null: a cache in
    // DecodeCache::default_folder(), made on the first import.
    std::shared_ptr<DecodeCache> cache{};
    // The thread that computes overviews; null: one is started on the first
    // import. A worker shared with other Projects, or one a test keeps busy,
    // goes here.
    std::shared_ptr<BackgroundWorker> worker{};
};

// One cell of the Grid, holding at most one clip (GRID-1).
struct Slot {
    std::optional<AudioClip> clip;
};

// A column of the Grid: one Slot for each Scene, top to bottom (GRID-1).
struct AudioTrack {
    TrackId id{};
    std::string name;
    std::vector<Slot> slots;
    // The track's mixer strip: volume, pan, mute and solo (MIX-1..4).
    MixerStrip mixer;
};

// The document: the Project's tracks, Scenes and clips, kept on the UI
// thread. The engine plays it once compiled (Engine::update()); nothing here
// is touched by the audio thread.
//
// So far it holds Audio Tracks and their Slots; Scenes are the rows of Slots.
class Project {
public:
    // The number of Scenes a new Project starts with (proposed).
    static constexpr std::size_t default_scene_count = 8;

    // An empty Project kept in `folder` (PRJ-1), with `scene_count` Scenes
    // and no tracks. Nothing is written until media is imported.
    explicit Project(std::filesystem::path folder,
                     std::size_t scene_count = default_scene_count,
                     MediaServices services = {});

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }
    [[nodiscard]] std::size_t scene_count() const noexcept { return scene_count_; }
    // Left to right.
    [[nodiscard]] const std::vector<AudioTrack>& tracks() const noexcept { return tracks_; }
    // Throws std::out_of_range if there is no such track.
    [[nodiscard]] const AudioTrack& track(TrackId id) const;

    // The Project's one time signature (TR-5), 4/4 until set. The engine plays
    // it once handed the Project with Engine::update().
    [[nodiscard]] TimeSignature time_signature() const noexcept { return time_signature_; }
    // Throws std::invalid_argument unless the signature is valid
    // (TimeSignature::valid()); the Project is then unchanged.
    void set_time_signature(TimeSignature signature);

    // The global launch quantization (TR-10), one bar until set.
    [[nodiscard]] LaunchQuantization launch_quantization() const noexcept
    {
        return launch_quantization_;
    }
    void set_launch_quantization(LaunchQuantization quantization) noexcept
    {
        launch_quantization_ = quantization;
    }

    // Sets the launch quantization of the clip in the Slot of `track` in
    // Scene `scene` (TR-11): empty for Global. Throws std::out_of_range if
    // there is no such track or Scene, and std::invalid_argument if the Slot
    // is empty.
    void set_clip_launch_quantization(TrackId track, std::size_t scene,
                                      std::optional<LaunchQuantization> quantization);

    // ---- Mixer (MIX-1..4, MIX-7) -----------------------------------------
    //
    // These change the Project only; the engine plays them once handed the
    // Project with Engine::update(), or, for a change of mixer settings alone,
    // the cheaper Engine::update_mixer().

    // A track's volume in dB: clamped to at most +6 dB (MIX-1); -infinity is
    // silence. Throws std::invalid_argument for NaN and std::out_of_range if
    // there is no such track; the Project is then unchanged.
    void set_track_volume(TrackId track, double volume_db);
    // A track's pan from -1 (hard left) to +1 (hard right), clamped; 0 is the
    // centre (MIX-2). Throws as set_track_volume() does.
    void set_track_pan(TrackId track, double pan);
    void set_track_mute(TrackId track, bool mute);
    // Solos or un-solos a track (MIX-4). By default soloing is exclusive: every
    // other track is un-soloed. With `exclusive` false (the modifier), the
    // others keep their solo, so several can be soloed. Un-soloing never
    // touches other tracks.
    void set_track_solo(TrackId track, bool solo, bool exclusive = true);
    // Whether any track is soloed.
    [[nodiscard]] bool any_solo() const noexcept;

    // Main's volume in dB (MIX-7), 0 dB until set; limited as a track's.
    [[nodiscard]] double main_volume_db() const noexcept { return main_volume_db_; }
    void set_main_volume(double volume_db);

    // Takes every mixer setting from `other`: each track's strip (for the
    // tracks both have, matched by id) and Main's volume. Never allocates, so
    // the engine can keep a copy of the Project in step with update_mixer().
    void take_mixer_from(const Project& other) noexcept;

    // Adds an Audio Track with an empty Slot for each Scene, after the others.
    TrackId add_audio_track(std::string name);

    // Imports `file` (WAV, AIFF, FLAC, Ogg Vorbis or MP3) into the Slot of
    // `track` in Scene `scene`: reads it (AUD-1; compressed files are decoded
    // once into the cache outside the Project, AUD-3), copies it into the Project folder (AUD-2), and puts a new clip
    // holding its audio in the Slot, replacing any clip there (GRID-1). One
    // media file imported into several Slots is stored and held in memory
    // once.
    //
    // Throws std::out_of_range if there is no such track or Scene,
    // AudioFileError if the file cannot be read as audio, and
    // std::filesystem::filesystem_error if it cannot be copied; the Project is
    // then unchanged. Reads the whole file on the calling thread; the clip's
    // overview is computed on the background worker, and the clip is ready to
    // launch without it (AUD-4). Nothing is written beside `file`.
    const AudioClip& import_audio_clip(TrackId track, std::size_t scene,
                                       const std::filesystem::path& file);

    // Empties the Slot of `track` in Scene `scene`. Throws std::out_of_range
    // if there is no such track or Scene.
    void remove_clip(TrackId track, std::size_t scene);

private:
    Slot& slot(TrackId track, std::size_t scene);
    const AudioClip* loaded(const std::filesystem::path& file) const;
    std::shared_ptr<const WaveformOverview> start_overview(const std::filesystem::path& stored,
                                                           const std::shared_ptr<const AudioData>& audio);

    std::filesystem::path folder_;
    std::size_t scene_count_;
    std::vector<AudioTrack> tracks_;
    TimeSignature time_signature_;
    LaunchQuantization launch_quantization_;
    double main_volume_db_ = MixerStrip::default_volume_db;
    std::uint64_t next_id_ = 1;
    MediaServices services_;
};

} // namespace evenflow::engine
