// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace evenflow::engine {

// Stable identities for tracks and clips. They never change while the
// Project is open, whatever moves, so the engine can follow a playing clip
// through edits.
enum class TrackId : std::uint64_t {};
enum class ClipId : std::uint64_t {};
enum class SceneId : std::uint64_t {};

// A colour as 0xRRGGBB; a track, Scene or clip without one has the default.
using Colour = std::uint32_t;

// Thrown when an edit would put a clip where it cannot go: an audio clip on a
// MIDI Track (GRID-1). The Project is then unchanged.
class IncompatibleSlot : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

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
    // The clip's own launch quantization (TR-11); empty for Global, the
    // default, which follows the Project's.
    std::optional<LaunchQuantization> launch_quantization{};
    std::optional<Colour> colour{};
};

// One cell of the Grid, holding at most one clip (GRID-1).
struct Slot {
    std::optional<AudioClip> clip;
};

enum class TrackKind : std::uint8_t { audio, midi };

// Whether a clip of audio may sit on a track of this kind (GRID-1).
[[nodiscard]] constexpr bool accepts_audio_clips(TrackKind kind) noexcept
{
    return kind == TrackKind::audio;
}

// A column of the Grid: one Slot for each Scene, top to bottom (GRID-1). A
// MIDI Track holds no clips yet and does not play.
struct Track {
    TrackId id{};
    TrackKind kind = TrackKind::audio;
    std::string name;
    std::optional<Colour> colour{};
    std::vector<Slot> slots;
};

// A row of the Grid (GRID-12). Its number is its position.
struct Scene {
    SceneId id{};
    std::string name; // may be empty
    std::optional<Colour> colour{};
};

// The document: the Project's tracks, Scenes and clips, kept on the UI
// thread. The engine plays it once compiled (Engine::update()); nothing here
// is touched by the audio thread.
//
// It holds the tracks, the Scenes and the Slots between them. Every edit keeps
// the ids of what it does not remove, so playback follows tracks and clips
// through reordering (GRID-6). Scenes are addressed by position, which
// changes when one moves; `scenes()` gives their stable ids.
class Project {
public:
    // The number of Scenes a new Project starts with (proposed).
    static constexpr std::size_t default_scene_count = 8;

    // An empty Project kept in `folder` (PRJ-1), with `scene_count` Scenes
    // and no tracks. Nothing is written until media is imported.
    explicit Project(std::filesystem::path folder,
                     std::size_t scene_count = default_scene_count);

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }
    [[nodiscard]] std::size_t scene_count() const noexcept { return scenes_.size(); }
    // Top to bottom.
    [[nodiscard]] const std::vector<Scene>& scenes() const noexcept { return scenes_; }
    // Left to right.
    [[nodiscard]] const std::vector<Track>& tracks() const noexcept { return tracks_; }
    // Throws std::out_of_range if there is no such track.
    [[nodiscard]] const Track& track(TrackId id) const;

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

    // Adds an Audio Track with an empty Slot for each Scene, after the others.
    TrackId add_audio_track(std::string name);
    // Adds a MIDI Track the same way. It takes no audio clips and plays
    // nothing yet.
    TrackId add_midi_track(std::string name);

    // Track editing (GRID-6). Each throws std::out_of_range for a track that
    // does not exist.
    //
    // Deletes the track and its clips.
    void remove_track(TrackId track);
    // Adds a copy after `track`, named "<name> copy", with copies of its
    // clips (new ids, sharing the audio); returns its id.
    TrackId duplicate_track(TrackId track);
    void rename_track(TrackId track, std::string name);
    void set_track_colour(TrackId track, std::optional<Colour> colour);
    // Moves the track to position `index` (clamped to the last), shifting
    // the others.
    void move_track(TrackId track, std::size_t index);

    // Scene editing (GRID-6, GRID-12). Each throws std::out_of_range for a
    // Scene that does not exist.
    //
    // Adds an empty Scene at `index` (clamped to the end), the others
    // shifting down; returns its id.
    SceneId add_scene(std::string name = {}, std::size_t index = static_cast<std::size_t>(-1));
    // Deletes the Scene and the clips in its row.
    void remove_scene(std::size_t scene);
    // Adds a copy just below, with copies of its clips; returns its id.
    SceneId duplicate_scene(std::size_t scene);
    void rename_scene(std::size_t scene, std::string name);
    void set_scene_colour(std::size_t scene, std::optional<Colour> colour);
    // Moves the Scene to position `index` (clamped to the last), with its row.
    void move_scene(std::size_t scene, std::size_t index);

    // Clip editing (GRID-6). Each throws std::out_of_range if there is no
    // such track or Scene, and std::invalid_argument if a Slot that must hold
    // a clip is empty.
    void rename_clip(TrackId track, std::size_t scene, std::string name);
    void set_clip_colour(TrackId track, std::size_t scene, std::optional<Colour> colour);
    // Moves the clip to another Slot, keeping its id, and replacing any clip
    // there. Throws IncompatibleSlot if the target track cannot hold it.
    void move_clip(TrackId from_track, std::size_t from_scene, TrackId to_track,
                   std::size_t to_scene);
    // Copies the clip (a new id, the same audio) to another Slot, replacing
    // any clip there. Throws IncompatibleSlot as move_clip() does.
    const AudioClip& copy_clip(TrackId from_track, std::size_t from_scene, TrackId to_track,
                               std::size_t to_scene);
    // Copies the clip into the next empty Slot below it on its track; returns
    // that Scene's position, or nothing (and changes nothing) if there is none.
    std::optional<std::size_t> duplicate_clip(TrackId track, std::size_t scene);

    // Imports `file` into the Slot of `track` in Scene `scene`: reads it
    // (AUD-1), copies it into the Project folder (AUD-2), and puts a new clip
    // holding its audio in the Slot, replacing any clip there (GRID-1). One
    // media file imported into several Slots is stored and held in memory
    // once.
    //
    // Throws std::out_of_range if there is no such track or Scene,
    // AudioFileError if the file cannot be read as audio, and
    // std::filesystem::filesystem_error if it cannot be copied; the Project is
    // then unchanged. Reads the whole file on the calling thread.
    const AudioClip& import_audio_clip(TrackId track, std::size_t scene,
                                       const std::filesystem::path& file);

    // Empties the Slot of `track` in Scene `scene`. Throws std::out_of_range
    // if there is no such track or Scene.
    void remove_clip(TrackId track, std::size_t scene);

private:
    Slot& slot(TrackId track, std::size_t scene);
    Scene& scene_at(std::size_t scene);
    TrackId add_track(TrackKind kind, std::string name);
    AudioClip copy_of(const AudioClip& clip);
    std::shared_ptr<const AudioData> loaded(const std::filesystem::path& file) const;

    std::filesystem::path folder_;
    std::vector<Scene> scenes_;
    std::vector<Track> tracks_;
    TimeSignature time_signature_;
    LaunchQuantization launch_quantization_;
    std::uint64_t next_id_ = 1;
};

} // namespace evenflow::engine
