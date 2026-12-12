// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/media.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/waveform_overview.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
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
enum class DeviceId : std::uint64_t {};

// Thrown when an edit would put a clip where it cannot go: an audio clip on a
// MIDI Track or a MIDI clip on an Audio Track (GRID-1). The Project is then
// unchanged.
class IncompatibleSlot : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

// A colour, as red, green and blue from 0 to 255.
struct Colour {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
    friend constexpr bool operator==(const Colour&, const Colour&) noexcept = default;
};

// Why a clip's media is not loaded (AUD-50). It is a state found when the file
// is looked for, never part of the document (PRJ-3): the clip keeps every
// setting and its reference while the file is away.
struct MediaFault {
    enum class Kind : std::uint8_t {
        missing,    // there is no file where the clip names one
        unreadable, // the file is there but cannot be read or decoded
        mismatched, // the file is there but the clip plays a part that is not in it
    };

    Kind kind = Kind::missing;
    // In words for the user, naming the file.
    std::string message;

    friend bool operator==(const MediaFault&, const MediaFault&) = default;
};

// A clip of audio in a Slot.
struct AudioClip {
    // The loudest gain a clip can have, in decibels (AUD-42).
    static constexpr double max_gain_db = 24.0;
    // The most a clip is transposed, in semitones either way, and detuned, in
    // cents either way (AUD-43).
    static constexpr int max_transpose = 48;
    static constexpr double max_detune_cents = 50.0;

    ClipId id{};
    // The file's name without its extension (AUD-45).
    std::string name;
    // The media file, relative to the Project folder (PRJ-4).
    std::filesystem::path file;
    // The file's audio, held in memory so a launch never waits for the disk
    // (GRID-20). Clips of the same media file share it.
    //
    // Null while the clip is offline (AUD-50): its file is missing or cannot
    // be used, `fault` says why, and the clip plays silence. Everything else
    // about the clip stays as it was, and is saved as it was.
    std::shared_ptr<const AudioData> audio;
    // Set exactly when the clip is offline and its media was looked for
    // (AUD-50).
    std::optional<MediaFault> fault{};
    // The waveform overview of the audio, filled in by a background thread
    // after the import (AUD-4): the clip plays before it is complete. Shared
    // with the clips that share the audio.
    std::shared_ptr<const WaveformOverview> overview;
    // The clip's own launch quantization (TR-11); empty for Global, the
    // default, which follows the Project's.
    std::optional<LaunchQuantization> launch_quantization{};

    // The part of the file that plays (AUD-40), in frames of the file at its
    // own sample rate, so it does not depend on the device's: from `start`
    // up to, not including, `end`. Without an end, to the end of the file.
    std::size_t start = 0;
    std::optional<std::size_t> end{};
    // Gain in decibels, -infinity to max_gain_db (AUD-42).
    double gain_db = 0.0;
    // Short fades where playback starts and ends inside the file (AUD-44).
    bool declick = true;
    // An inactive clip does not play when launched (AUD-46).
    bool active = true;
    // Empty: the track's colour (AUD-45).
    std::optional<Colour> colour{};
    // For display only (AUD-47); empty: the Project's.
    std::optional<TimeSignature> time_signature{};

    // Stretch (AUD-10): on, the clip follows the Project tempo and its
    // positions below are musical, in ticks (AUD-11); off, it plays at its
    // own speed and `start` and `end` above are its positions. The settings
    // below are kept while Stretch is off, so turning it on again restores
    // them.
    bool stretch = false;
    StretchMode stretch_mode = StretchMode::repitch;
    // Where the audio sits in the clip (AUD-21): at least one Anchor once the
    // clip has been stretched. Between two the audio is stretched evenly; past
    // the ends, at the speed of the nearest segment, or, with one Anchor, at
    // `source_tempo`.
    std::vector<Anchor> anchors;
    Tempo source_tempo;
    // The part of a stretched clip that plays, in ticks of the clip (AUD-40):
    // from `start_tick` up to, not including, `end_tick`; without an end, to
    // where the file's audio ends.
    Tick start_tick = 0;
    std::optional<Tick> end_tick{};
    // Loop (AUD-41): only a stretched clip can loop (AUD-12). A looping clip
    // plays from `start_tick` to the end of the loop, then loops for as long
    // as it plays, so `start_tick` before `loop_start` is a lead-in. Without
    // `loop_start` the loop starts at `start_tick`; without `loop_length`
    // it runs to the end of the clip's region.
    bool loop = false;
    std::optional<Tick> loop_start{};
    std::optional<Tick> loop_length{};

    // Pitch (AUD-43): the clip's pitch is moved by `transpose` semitones and
    // `detune_cents` cents without changing its timing. It needs Stretch on
    // and High quality (AUD-30); the values are kept, but do not sound, while
    // the clip is in Repitch or unstretched. `preserve_formants` keeps the
    // timbre of voices where it is when the pitch moves.
    int transpose = 0;
    double detune_cents = 0.0;
    bool preserve_formants = false;

    // The factor the clip's frequencies are multiplied by: exactly 1 without a
    // transposition or detune.
    [[nodiscard]] double pitch_scale() const;
    // The pitch scale that sounds: 1 unless the clip is stretched in High
    // quality.
    [[nodiscard]] double sounding_pitch_scale() const
    {
        return stretch && stretch_mode == StretchMode::high_quality ? pitch_scale() : 1.0;
    }

    // Whether the clip's media is not loaded (AUD-50).
    [[nodiscard]] bool offline() const noexcept { return audio == nullptr; }

    // The end of the part that plays: `end`, or the file's end.
    [[nodiscard]] std::size_t region_end() const noexcept
    {
        return end.value_or(audio ? audio->frames() : 0);
    }
    // The end of a stretched clip's region in ticks: `end_tick`, or where the
    // file's last frame falls through the Anchors. Needs `audio` and Anchors.
    [[nodiscard]] Tick region_end_tick() const;
    // The tempo the Anchors imply (AUD-23): from the first to the last, or
    // `source_tempo` with one Anchor.
    [[nodiscard]] Tempo implied_tempo() const;

    friend bool operator==(const AudioClip&, const AudioClip&) = default;
};

// A clip of notes in a Slot of a MIDI Track (MID-1..3, MID-10). It keeps no
// link to the `.mid` file it may have been imported from, and holds its notes
// itself: they are Project data, saved in the document (MID-2).
struct MidiClip {
    ClipId id{};
    std::string name;
    // How long the clip is, in ticks: one bar of the Project's time signature
    // when created empty (MID-1).
    Tick length = 0;
    // The notes, in note_order(), with no two of one pitch overlapping
    // (valid_notes(), MID-3). Edits keep that true (MID-25).
    std::vector<MidiNote> notes;

    // The part of the clip that plays (MID-10, AUD-40), in ticks from the
    // clip's start: from `start` up to, not including, the region's end,
    // `end`, or without one the clip's length. Without a loop, the clip plays
    // from start to end and stops.
    Tick start = 0;
    std::optional<Tick> end{};
    // Loop (MID-10, AUD-41), on by default: a looping clip plays from `start`
    // to the end of the loop, then loops for as long as it plays. Without
    // `loop_start` the loop starts at `start`; without `loop_length` it runs
    // to the end of the clip's region.
    bool loop = true;
    std::optional<Tick> loop_start{};
    std::optional<Tick> loop_length{};
    // The clip's own launch quantization (TR-11); empty for Global.
    std::optional<LaunchQuantization> launch_quantization{};
    // An inactive clip does not play when launched (AUD-46).
    bool active = true;
    // Empty: the track's colour (AUD-45).
    std::optional<Colour> colour{};
    // For display only (AUD-47); empty: the Project's.
    std::optional<TimeSignature> time_signature{};

    // Where the region ends: `end`, or the clip's length.
    [[nodiscard]] Tick region_end() const noexcept { return end.value_or(length); }
    // Where the loop starts and ends: its own start (or the region's) and its
    // length (or what is left of the region).
    [[nodiscard]] Tick loop_begin() const noexcept { return loop_start.value_or(start); }
    [[nodiscard]] Tick loop_end() const noexcept
    {
        return loop_begin() + loop_length.value_or(region_end() - loop_begin());
    }

    friend bool operator==(const MidiClip&, const MidiClip&) = default;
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

// A media file that clips name and that is not loaded (AUD-50): the file as
// the clips name it, why, and the clips, in track and Scene order.
struct OfflineMedia {
    std::filesystem::path file;
    MediaFault fault;
    std::vector<ClipId> clips;
};

// Why `clip`, as it is, cannot play `audio` (AUD-50): it plays a part that is
// not in the file, has Anchors outside it, or starts after it ends. Empty if
// it fits. Used when a file is opened or relinked, so a clip that is playing
// always has a region and Anchors inside its audio.
[[nodiscard]] std::optional<std::string>
media_mismatch(const AudioClip& clip, const std::shared_ptr<const AudioData>& audio);

// One cell of the Grid, holding at most one clip (GRID-1).
//
// An Audio Track's Slots hold audio clips (`clip`) and a MIDI Track's hold MIDI
// clips (`midi_clip`); never both at once.
struct Slot {
    std::optional<AudioClip> clip;
    std::optional<MidiClip> midi_clip;

    [[nodiscard]] bool empty() const noexcept { return !clip && !midi_clip; }

    friend bool operator==(const Slot&, const Slot&) = default;
};

enum class TrackKind : std::uint8_t { audio, midi };

// Whether a clip of audio may sit on a track of this kind (GRID-1).
[[nodiscard]] constexpr bool accepts_audio_clips(TrackKind kind) noexcept
{
    return kind == TrackKind::audio;
}
// Whether a MIDI clip may sit on a track of this kind (GRID-1).
[[nodiscard]] constexpr bool accepts_midi_clips(TrackKind kind) noexcept
{
    return kind == TrackKind::midi;
}

// Where a MIDI Track sends its notes (TRK-12): a MIDI output port, named as the
// user named it in the device settings (PRJ-5), and a channel from 1 to 16.
// The ports themselves are device settings that the Project never holds.
struct MidiOutputTarget {
    static constexpr std::uint8_t min_channel = 1;
    static constexpr std::uint8_t max_channel = 16;

    std::string port;
    std::uint8_t channel = min_channel;

    friend bool operator==(const MidiOutputTarget&, const MidiOutputTarget&) = default;
};

// The CV level device (CV-20): a device on any track that sends a voltage to
// one CV output, and passes the track's audio and notes through unchanged
// (CV-21). The output is named, as Projects refer to CV outputs by name
// (CV-3); the CV outputs themselves are device settings that the Project
// never holds (PRJ-5).
struct CvLevelDevice {
    DeviceId id{};
    // The CV output it sends to; none means it sends nothing.
    std::optional<std::string> output;
    // The level parameter's Base Value, in volts across the output's span: a
    // voltage beyond what the output can produce is clamped there (CV-4).
    double level_volts = 0.0;

    friend bool operator==(const CvLevelDevice&, const CvLevelDevice&) = default;
};

// How a clock pulse's width is given (CV-31).
enum class ClockWidthMode : std::uint8_t {
    percent,      // a share of the pulse period
    milliseconds, // a fixed time
};

// The clock output device (CV-30, CV-31, CV-33): a device on any track that
// sends clock pulses to one CV output while the transport runs, and passes the
// track's audio and notes through unchanged. The output is named, as for the CV
// level device. The reset and run outputs (CV-32) join it later as further
// optional output names.
struct ClockDevice {
    // The rates, in pulses per quarter note (CV-31). Every one divides the
    // tick base (ticks_per_quarter_note) into whole ticks.
    static constexpr std::array<std::uint8_t, 7> rates{1, 2, 4, 8, 12, 24, 48};
    static constexpr std::uint8_t default_rate = 4;
    // A pulse's high level, in volts across the output's span: +5 V, as the
    // pitch and gate device's gate (proposed; the spec leaves it open).
    static constexpr double high_volts = 5.0;
    // The width as a share of the pulse period, in per cent (CV-31). The output
    // always falls at least one frame before the next pulse, whatever the share.
    static constexpr double default_width_percent = 50.0;
    static constexpr double min_width_percent = 1.0;
    static constexpr double max_width_percent = 99.0;
    // The width as a fixed time, in milliseconds (CV-31; the limits are proposed).
    static constexpr double default_width_ms = 5.0;
    static constexpr double min_width_ms = 0.1;
    static constexpr double max_width_ms = 1000.0;

    DeviceId id{};
    // The CV output it sends to; none means it sends nothing.
    std::optional<std::string> output;
    std::uint8_t pulses_per_quarter = default_rate;
    ClockWidthMode width_mode = ClockWidthMode::percent;
    // Both widths are kept, so switching the mode back finds the other as it was.
    double width_percent = default_width_percent;
    double width_ms = default_width_ms;

    // Whether `rate` is one of the rates.
    [[nodiscard]] static constexpr bool is_rate(int rate) noexcept
    {
        for (const std::uint8_t allowed : rates) {
            if (allowed == rate) {
                return true;
            }
        }
        return false;
    }

    friend bool operator==(const ClockDevice&, const ClockDevice&) = default;
};

// The CV outputs one voice of the pitch and gate device sends to (CV-10), by
// name as Projects refer to CV outputs (CV-3). An unassigned output (none) is
// simply not sent.
struct PitchGateVoiceOutputs {
    std::optional<std::string> pitch;
    std::optional<std::string> gate;
    // Velocity is optional by nature (CV-14): used only when assigned.
    std::optional<std::string> velocity;

    friend bool operator==(const PitchGateVoiceOutputs&, const PitchGateVoiceOutputs&) = default;
};

// Which output of a voice.
enum class PitchGateOutput : std::uint8_t { pitch, gate, velocity };

// The pitch and gate device (CV-10..CV-14, CV-16): an Instrument for MIDI
// Tracks that turns its notes into voltages on CV outputs, so a MIDI Track can
// play eurorack gear. A MIDI Track holds it or a plugin Instrument in its
// Instrument position, never both (Track::instrument, PLG-4).
//
// It has one voice for now, monophonic with last-note priority; `voices` holds
// each voice's outputs so that more can follow without changing the document.
struct PitchGateDevice {
    // How many voices the device has (CV-10: up to 16 later).
    static constexpr std::size_t max_voices = 1;
    // The note that produces 0 V (CV-11), a MIDI note.
    static constexpr std::uint8_t default_reference_note = 60;
    static constexpr std::uint8_t max_reference_note = 127;
    // Transpose, in semitones either way, and fine tune, in cents either way
    // (CV-11).
    static constexpr int max_transpose = 48;
    static constexpr double max_fine_tune_cents = 100.0;
    // The pitch bend's range, in semitones either way (CV-12).
    static constexpr double default_bend_range = 2.0;
    static constexpr double max_bend_range = 48.0;
    // The gate's high level, in volts (CV-13).
    static constexpr double default_gate_volts = 5.0;
    static constexpr double min_gate_volts = 1.0;
    static constexpr double max_gate_volts = 10.0;
    // How long the gate drops when a voice moves straight to a new note, in
    // milliseconds; 0 turns it off (CV-13; proposed, as is the upper limit).
    static constexpr double default_retrigger_ms = 2.0;
    static constexpr double max_retrigger_ms = 100.0;
    // The voltage velocity 127 gives, and velocity 1 gives 0 V (CV-14).
    static constexpr double default_velocity_max_volts = 5.0;
    static constexpr double min_velocity_max_volts = 0.1;
    static constexpr double max_velocity_max_volts = 10.0;

    DeviceId id{};
    // One entry for each voice, in voice order; never empty.
    std::vector<PitchGateVoiceOutputs> voices = std::vector<PitchGateVoiceOutputs>(1);
    std::uint8_t reference_note = default_reference_note;
    int transpose = 0;
    double fine_tune_cents = 0.0;
    double bend_range = default_bend_range;
    double gate_volts = default_gate_volts;
    double retrigger_ms = default_retrigger_ms;
    double velocity_max_volts = default_velocity_max_volts;

    friend bool operator==(const PitchGateDevice&, const PitchGateDevice&) = default;
};

// A Plugin in a track's chain (TRK-1): its Instrument or an audio effect. It
// runs in the shared Sandbox (ADR 0005, PLG-11). The Project names it by format
// and id; where its file is belongs to the user's settings, with the scan
// (PRJ-5).
// Its state is the plugin's own opaque bytes, kept in `state/<id>.bin` in the
// Project folder, not in the document (PRJ-13, PLG-50): the device id names the
// file.
struct PluginDevice {
    DeviceId id{};
    PluginFormat format = PluginFormat::clap;
    // The format's id for the plugin (reverse-domain for CLAP, the class id
    // as 32 hex digits for VST3).
    std::string plugin_id;
    // The plugin's name, kept to show if the plugin goes missing (PLG-50).
    std::string name;
    // Whether it takes part in the chain (TRK-3). A switched-off device passes
    // its input through unchanged and is given no audio to process, but the
    // engine keeps its instance loaded, so switching it on again does not load
    // it again. An Instrument that is off plays nothing: it has no audio input
    // to pass through. Saved only when off (PRJ-3); a file without it reads as on.
    bool enabled = true;

    friend bool operator==(const PluginDevice&, const PluginDevice&) = default;
};

// A column of the Grid: one Slot for each Scene, top to bottom (GRID-1). A
// MIDI Track holds MIDI clips and plays them through its Instrument (TRK-1), or,
// without one, out of its MIDI output if it has one (TRK-12).
struct Track {
    TrackId id{};
    TrackKind kind = TrackKind::audio;
    std::string name;
    std::optional<Colour> colour{};
    std::vector<Slot> slots;
    // The track's mixer strip: volume, pan, mute and solo (MIX-1..4).
    MixerStrip mixer;
    // The CV level devices on the track, on an Audio Track or a MIDI Track
    // alike. They are the only devices there are for now; a chain of devices
    // in order (TRK-1) will hold them.
    std::vector<CvLevelDevice> cv_level_devices;
    // The clock output devices on the track, on an Audio Track or a MIDI Track
    // alike (CV-30).
    std::vector<ClockDevice> clock_devices;
    // The plugin in a MIDI Track's Instrument position, if any (TRK-1, PLG-4):
    // the track's notes play it, and its sound is the track's. Always empty on
    // an Audio Track.
    std::optional<PluginDevice> instrument{};
    // The pitch and gate device in a MIDI Track's Instrument position, if any
    // (CV-10): instead of `instrument`, never with it. Always empty on an
    // Audio Track.
    std::optional<PitchGateDevice> pitch_gate{};
    // The plugin effects, in chain order (TRK-1, TRK-2): the track's audio
    // passes through each in turn on its way to the mixer strip. On a MIDI
    // Track that audio is its plugin Instrument's; without one (or with the
    // pitch and gate device, which makes no audio) they do not run.
    std::vector<PluginDevice> plugin_effects;
    // A MIDI Track's output (TRK-12): empty sends its notes nowhere. A track
    // with an Instrument (a plugin or the pitch and gate device) plays that
    // instead, and keeps the output it was given for when the Instrument goes. Always empty on an Audio Track.
    std::optional<MidiOutputTarget> midi_output;
    // The track's Modulators (LFO-1), in the order they were added. Their
    // Amounts are the Project's (Project::amounts()).
    std::vector<Lfo> modulators;

    friend bool operator==(const Track&, const Track&) = default;
};

// A row of the Grid (GRID-12). Its number is its position.
struct Scene {
    SceneId id{};
    std::string name; // may be empty
    std::optional<Colour> colour{};

    friend bool operator==(const Scene&, const Scene&) = default;
};

class Project;

// The document of a Project at one moment, kept for undo (PRJ-30): its tracks,
// with their Slots and devices, its Scenes, its tempo, time signature, launch
// quantization and Main volume, and its next id; not its folder or its media
// services, which an undo leaves alone. Made by Project::snapshot() and put
// back by Project::restore(); nothing else can change it.
//
// Tracks and Slots are held shared and immutable. A snapshot taken with the
// one before it shares every track and Slot that the edit between them did
// not change, and audio is shared with the clips as it always is, so a history
// of snapshots costs about what its edits changed (PRJ-31: it has no limit).
class ProjectSnapshot {
public:
    // The same document, shared or not.
    friend bool operator==(const ProjectSnapshot& a, const ProjectSnapshot& b);

    // About how many bytes of memory this snapshot holds that `other` does not
    // share with it: what keeping both costs over keeping `other` alone.
    // Counts the tracks, Slots, clips, notes and names, not the audio.
    [[nodiscard]] std::size_t bytes_beyond(const ProjectSnapshot& other) const;

private:
    friend class Project;

    // A track without its Slots, and the Slots, each shared.
    struct TrackPart {
        Track head;
        std::vector<std::shared_ptr<const Slot>> slots;
    };

    std::vector<Scene> scenes_;
    std::vector<std::shared_ptr<const TrackPart>> tracks_;
    std::vector<ModulationAmount> amounts_;
    Tempo tempo_;
    TimeSignature time_signature_;
    LaunchQuantization launch_quantization_;
    double main_volume_db_ = 0.0;
    std::uint64_t next_id_ = 1;
};

namespace detail {
// How project_file.cpp reads a document into a Project (PRJ-2).
struct ProjectFileAccess;
} // namespace detail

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
                     std::size_t scene_count = default_scene_count,
                     MediaServices services = {});

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }
    [[nodiscard]] std::size_t scene_count() const noexcept { return scenes_.size(); }
    // Top to bottom.
    [[nodiscard]] const std::vector<Scene>& scenes() const noexcept { return scenes_; }
    // Left to right.
    [[nodiscard]] const std::vector<Track>& tracks() const noexcept { return tracks_; }
    // Throws std::out_of_range if there is no such track.
    [[nodiscard]] const Track& track(TrackId id) const;

    // The Project's tempo (TR-4), 120 BPM until set. The Transport plays the
    // tempo it is given; this is the value saved with the Project, which the
    // app hands to the Transport when the Project opens.
    [[nodiscard]] Tempo tempo() const noexcept { return tempo_; }
    void set_tempo(Tempo tempo) noexcept { tempo_ = tempo; }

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

    // Properties of the clip in the Slot of `track` in Scene `scene`. All
    // throw std::out_of_range if there is no such track or Scene, and
    // std::invalid_argument if the Slot is empty or the value is not valid
    // (the clip is then unchanged). Engine::update() hands them to the
    // engine; a playing clip takes them up within one block without a click
    // (AUD-48).
    //
    // The region (AUD-40) of an unstretched clip, in frames of the file:
    // `start` must be before `end`, and `end` no later than the file's
    // length; an empty `end` is the file's end.
    void set_clip_region(TrackId track, std::size_t scene, std::size_t start,
                         std::optional<std::size_t> end);
    // Stretch on or off (AUD-10). Turning it on for a clip with no Anchors
    // yet fits it as an import does (AUD-20), to the Project's tempo and time
    // signature. Turning it off ends the clip's loop (AUD-12).
    void set_clip_stretch(TrackId track, std::size_t scene, bool stretch);
    void set_clip_stretch_mode(TrackId track, std::size_t scene, StretchMode mode);
    // Transposes by `semitones` (AUD-43), within AudioClip::max_transpose
    // either way. Throws std::invalid_argument outside that, or if the clip is
    // not stretched in High quality (AUD-30).
    void set_clip_transpose(TrackId track, std::size_t scene, int semitones);
    // Detunes by `cents`, within AudioClip::max_detune_cents either way; same
    // requirements.
    void set_clip_detune_cents(TrackId track, std::size_t scene, double cents);
    void set_clip_preserve_formants(TrackId track, std::size_t scene, bool preserve);
    // Replaces the Anchors (AUD-21, AUD-26): see valid_anchors(). The clip's
    // region and loop stay where they are in ticks.
    void set_clip_anchors(TrackId track, std::size_t scene, std::vector<Anchor> anchors);
    // The speed of a clip with one Anchor (AUD-23); with more, the Anchors
    // give the speed and this is only kept in step with them.
    void set_clip_source_tempo(TrackId track, std::size_t scene, Tempo tempo);
    // The region of a stretched clip in ticks (AUD-11, AUD-40): `start` must
    // be before `end`; an empty `end` is where the audio ends.
    void set_clip_tick_region(TrackId track, std::size_t scene, Tick start,
                              std::optional<Tick> end);
    // Loop on or off, with a loop start and length in ticks (AUD-41); empty
    // is the clip's whole region. Throws unless the clip is stretched, when
    // turning the loop on (AUD-12), and unless `length` is positive.
    void set_clip_loop(TrackId track, std::size_t scene, bool loop,
                       std::optional<Tick> loop_start = std::nullopt,
                       std::optional<Tick> loop_length = std::nullopt);
    // -infinity up to AudioClip::max_gain_db (AUD-42).
    void set_clip_gain_db(TrackId track, std::size_t scene, double gain_db);
    void set_clip_declick(TrackId track, std::size_t scene, bool declick);
    void set_clip_active(TrackId track, std::size_t scene, bool active);
    // Never renames the file (AUD-45).
    void set_clip_name(TrackId track, std::size_t scene, std::string name);
    void set_clip_colour(TrackId track, std::size_t scene, std::optional<Colour> colour);
    void set_clip_time_signature(TrackId track, std::size_t scene,
                                 std::optional<TimeSignature> signature);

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
    // Adds a MIDI Track the same way. It takes MIDI clips and no audio clips.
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

    // ---- MIDI output and MIDI clips (TRK-12, MID-1..3, MID-10) ----------------
    //
    // These change the Project only; the engine plays them once handed the
    // Project with Engine::update(). Each throws std::out_of_range if there is
    // no such track or Scene, IncompatibleSlot if the track is not a MIDI
    // Track, and std::invalid_argument if the Slot holds no MIDI clip or a
    // value is not valid (the clip is then unchanged).

    // Where a MIDI Track sends its notes (TRK-12); empty for nowhere. Throws
    // std::invalid_argument for an empty port name or a channel not from 1 to
    // 16, and IncompatibleSlot for an Audio Track.
    void set_track_midi_output(TrackId track, std::optional<MidiOutputTarget> output);

    // Creates an empty clip in the Slot, replacing any clip there (MID-1): one
    // bar of the Project's time signature long, looping.
    const MidiClip& create_midi_clip(TrackId track, std::size_t scene);
    // Imports the notes of the Standard MIDI File `file` into the Slot and the
    // Slots below it (MID-2): a clip for each track of the file that holds
    // notes, in order, replacing any clips there; if the file has more tracks
    // than there are Scenes left, Scenes are added at the end. A clip keeps no
    // link to the file, and the file is neither changed nor copied into the
    // Project folder. Tempo and time signature in the file are ignored. A
    // clip is named after its track in the file, or else after the file, and
    // is as long as its notes, in whole bars of the Project's time signature
    // (at least one). Returns the ids of the new clips, top to bottom.
    //
    // Throws MidiFileError if the file cannot be read as a MIDI file or holds
    // no notes; the Project is then unchanged.
    std::vector<ClipId> import_midi_file(TrackId track, std::size_t scene,
                                         const std::filesystem::path& file);

    // Adds a note, keeping the clip's notes free of overlaps (MID-3, MID-25).
    void add_midi_note(TrackId track, std::size_t scene, const MidiNote& note);
    // Moves, resizes or copies several notes in one change (MID-23..25): see
    // place_notes(). Throws what it does, and for a clip that is not there as
    // add_midi_note() does; the clip is then unchanged.
    void place_midi_notes(TrackId track, std::size_t scene,
                          std::span<const NotePlacement> placements, bool copy);
    // Removes the notes at `indices` in the clip's notes, all or none. Throws
    // std::out_of_range for an index past the last note and
    // std::invalid_argument for one given twice.
    void remove_midi_notes(TrackId track, std::size_t scene,
                           std::span<const std::size_t> indices);
    // Removes the note at `index` in the clip's notes. Throws std::out_of_range
    // for an index past the last.
    void remove_midi_note(TrackId track, std::size_t scene, std::size_t index);

    // The clip's length in ticks, above 0, and at least as far as its region
    // reaches.
    void set_midi_clip_length(TrackId track, std::size_t scene, Tick length);
    // The part that plays (MID-10): `start` from 0, before `end`; `end` within
    // the clip's length, empty for the length.
    void set_midi_clip_region(TrackId track, std::size_t scene, Tick start,
                              std::optional<Tick> end);
    // Loop on or off, with a loop start and length in ticks; empty is the
    // clip's region (MID-10). `length` must be positive.
    void set_midi_clip_loop(TrackId track, std::size_t scene, bool loop,
                            std::optional<Tick> loop_start = std::nullopt,
                            std::optional<Tick> loop_length = std::nullopt);
    void set_midi_clip_active(TrackId track, std::size_t scene, bool active);
    void set_midi_clip_name(TrackId track, std::size_t scene, std::string name);
    void set_midi_clip_colour(TrackId track, std::size_t scene, std::optional<Colour> colour);
    void set_midi_clip_time_signature(TrackId track, std::size_t scene,
                                      std::optional<TimeSignature> signature);
    void set_midi_clip_launch_quantization(TrackId track, std::size_t scene,
                                           std::optional<LaunchQuantization> quantization);

    // ---- CV level devices (CV-20, CV-21) --------------------------------------
    //
    // These change the Project only; the engine plays them once handed the
    // Project with Engine::update(). Each throws std::out_of_range if there is
    // no such track or device, and std::invalid_argument for a level that is
    // not a finite number of volts or an empty output name; the Project is
    // then unchanged.

    // Adds a device to the track, after the others.
    DeviceId add_cv_level_device(TrackId track, std::optional<std::string> output = std::nullopt,
                                 double level_volts = 0.0);
    void remove_cv_level_device(TrackId track, DeviceId device);
    // The CV output the device sends to, or none (it then sends nothing).
    void set_cv_level_output(TrackId track, DeviceId device, std::optional<std::string> output);
    void set_cv_level(TrackId track, DeviceId device, double level_volts);

    // ---- Clock output devices (CV-30, CV-31) ----------------------------------
    //
    // As the CV level devices: they change the Project only. Each throws
    // std::out_of_range if there is no such track or device, and
    // std::invalid_argument, changing nothing, for an empty output name, a rate
    // that is not one of ClockDevice::rates or a width outside its limits.

    DeviceId add_clock_device(TrackId track, std::optional<std::string> output = std::nullopt);
    void remove_clock_device(TrackId track, DeviceId device);
    void set_clock_output(TrackId track, DeviceId device, std::optional<std::string> output);
    void set_clock_rate(TrackId track, DeviceId device, int pulses_per_quarter);
    void set_clock_width_mode(TrackId track, DeviceId device, ClockWidthMode mode);
    void set_clock_width_percent(TrackId track, DeviceId device, double percent);
    void set_clock_width_ms(TrackId track, DeviceId device, double milliseconds);

    // ---- Plugins (TRK-1, PLG-4, PLG-11) ---------------------------------------
    //
    // These change the Project only; the engine loads and plays them once
    // handed the Project with Engine::update().

    // Puts `plugin` in the MIDI Track's Instrument position, replacing the
    // Instrument there. Throws std::out_of_range if there is no such track,
    // and std::invalid_argument, changing nothing, unless the track is a MIDI
    // Track and the plugin an instrument (is_instrument(), PLG-4).
    DeviceId set_instrument(TrackId track, const PluginInfo& plugin);
    // Takes the track's Instrument away, if it has one. Throws
    // std::out_of_range if there is no such track.
    void remove_instrument(TrackId track);

    // ---- Pitch and gate device (CV-10..CV-14, CV-16) ---------------------------
    //
    // The device takes a MIDI Track's Instrument position, and a track has one
    // or the other: set_instrument() takes the device away, and
    // set_pitch_gate_device() a plugin Instrument. These change the Project
    // only; the engine plays them once handed the Project with
    // Engine::update(). Each throws std::out_of_range if there is no such
    // track or voice, or the track has no device (except
    // set_pitch_gate_device()), and std::invalid_argument, changing nothing,
    // for a value out of range (PitchGateDevice has the limits), an empty
    // output name, or a track that is not a MIDI Track.

    // Puts a new device, with the defaults and no outputs, in the MIDI Track's
    // Instrument position, replacing the Instrument or device there.
    DeviceId set_pitch_gate_device(TrackId track);
    // Takes the track's device away, if it has one.
    void remove_pitch_gate_device(TrackId track);
    // The CV output voice `voice` sends `which` to, or none (it then sends
    // nothing, CV-10).
    void set_pitch_gate_output(TrackId track, std::size_t voice, PitchGateOutput which,
                               std::optional<std::string> output);
    void set_pitch_gate_reference_note(TrackId track, int note);
    void set_pitch_gate_transpose(TrackId track, int semitones);
    void set_pitch_gate_fine_tune(TrackId track, double cents);
    void set_pitch_gate_bend_range(TrackId track, double semitones);
    void set_pitch_gate_gate_volts(TrackId track, double volts);
    void set_pitch_gate_retrigger(TrackId track, double milliseconds);
    void set_pitch_gate_velocity_max(TrackId track, double volts);

    // Adds `plugin` at the end of the track's chain of effects. Throws
    // std::out_of_range if there is no such track, and std::invalid_argument,
    // changing nothing, unless the plugin is an audio effect
    // (is_audio_effect(): an Instrument goes only in a MIDI Track's
    // Instrument position, PLG-4).
    DeviceId add_plugin_effect(TrackId track, const PluginInfo& plugin);
    // Throws std::out_of_range if there is no such track or effect.
    void remove_plugin_effect(TrackId track, DeviceId device);
    // Moves the effect to position `index` in the track's chain of effects
    // (TRK-2), the others keeping their order; an index past the end is the
    // end. Throws std::out_of_range if there is no such track or effect.
    void move_plugin_effect(TrackId track, DeviceId device, std::size_t index);
    // Switches the track's Instrument or effect `device` on or off (TRK-3).
    // Throws std::out_of_range if there is no such track or device on it.
    void set_plugin_enabled(TrackId track, DeviceId device, bool enabled);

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

    // Clip editing (GRID-6); a clip's name and colour are set with
    // set_clip_name() and set_clip_colour() above. Each throws
    // std::out_of_range if there is no such track or Scene, and
    // std::invalid_argument if a Slot that must hold a clip is empty.
    // Moves the clip (audio or MIDI) to another Slot, keeping its id, and
    // replacing any clip there. Throws IncompatibleSlot if the target track
    // cannot hold it.
    void move_clip(TrackId from_track, std::size_t from_scene, TrackId to_track,
                   std::size_t to_scene);
    // Copies the clip (a new id, the same audio) to another Slot, replacing
    // any clip there. Throws IncompatibleSlot as move_clip() does, and
    // std::invalid_argument if the Slot holds no audio clip.
    const AudioClip& copy_clip(TrackId from_track, std::size_t from_scene, TrackId to_track,
                               std::size_t to_scene);
    // The same for a MIDI clip.
    const MidiClip& copy_midi_clip(TrackId from_track, std::size_t from_scene, TrackId to_track,
                                   std::size_t to_scene);
    // Copies the clip into the next empty Slot below it on its track; returns
    // that Scene's position, or nothing (and changes nothing) if there is none.
    std::optional<std::size_t> duplicate_clip(TrackId track, std::size_t scene);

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
    //
    // With `fit_to_tempo` the clip is imported with Stretch on, fitted to the
    // Project's tempo as AUD-20 says: Anchors at its start and at the end of
    // the bar count it is guessed to last, and looping over the whole clip
    // (AUD-41). Without it, the clip plays at its own speed.
    //
    // With `MediaStorage::reference` the file is not copied: the clip names it
    // by its absolute path (AUD-2, PRJ-4).
    const AudioClip& import_audio_clip(TrackId track, std::size_t scene,
                                       const std::filesystem::path& file,
                                       bool fit_to_tempo = false,
                                       MediaStorage storage = MediaStorage::copy);

    // Collect (PRJ-12): copies every file the clips reference in place into the
    // Project folder's media folder, without duplicates, and makes the clips
    // refer to the copies. Returns how many clips changed. Throws
    // std::filesystem::filesystem_error if a file cannot be copied; the
    // clips are then unchanged (copies already made stay in `media`, unused).
    // Does I/O: never call it on the audio thread.
    //
    // A clip that is offline is left as it is (AUD-50): its file may not
    // exist to copy, and the reference stays what the document says. Returns
    // only the clips that changed.
    std::size_t collect_media();

    // ---- Missing media (AUD-50) ---------------------------------------------

    // The media files that clips name and that are not loaded, each once with
    // every clip that names it, in the order they first appear.
    [[nodiscard]] std::vector<OfflineMedia> offline_media() const;

    // Points every offline clip that names `missing` at `file` (AUD-50), and
    // loads it: one choice relinks them all. `file` is read first, so one that
    // is not audio changes nothing. Where it is kept follows the import rules
    // (AUD-2): a file inside the Project folder is referenced where it is; any
    // other is copied into `media` or referenced in place, as `storage` says.
    // Returns how many clips were relinked.
    //
    // Throws std::invalid_argument if no offline clip names `missing`, or if a
    // clip plays a part, or has Anchors, that are not in `file` (the message
    // names the clip); AudioFileError if the file cannot be read as audio; and
    // std::filesystem::filesystem_error if it cannot be copied. The Project
    // is then unchanged. Reads the whole file on the calling thread; the
    // overview is computed on the background worker.
    std::size_t relink_media(const std::filesystem::path& missing,
                             const std::filesystem::path& file,
                             MediaStorage storage = MediaStorage::copy);

    // Empties the Slot of `track` in Scene `scene`. Throws std::out_of_range
    // if there is no such track or Scene.
    void remove_clip(TrackId track, std::size_t scene);

    // ---- Modulation (LFO-1, MOD-2, MOD-9, MOD-10) ---------------------------
    //
    // These change the Project only; the engine plays them once handed the
    // Project with Engine::update(). Each throws std::out_of_range for a
    // track, Modulator or Amount that does not exist, and
    // std::invalid_argument for a value out of range; the Project is then
    // unchanged.

    // Adds a sine LFO at the default rate to the track, after its others.
    ModulatorId add_lfo(TrackId track);
    // Removes the LFO and its Amounts (MOD-12).
    void remove_lfo(ModulatorId lfo);
    // From Lfo::min_rate_hz to Lfo::max_rate_hz.
    void set_lfo_rate(ModulatorId lfo, double rate_hz);
    // The track that holds the LFO.
    [[nodiscard]] TrackId lfo_track(ModulatorId lfo) const;
    [[nodiscard]] const Lfo& lfo(ModulatorId lfo) const;

    // Every Amount, in the order they were made (MOD-9: no limit).
    [[nodiscard]] const std::vector<ModulationAmount>& amounts() const noexcept { return amounts_; }
    // Maps the LFO to `destination` with an Offset of `strength` (MOD-2,
    // MOD-10). For now the Destination is on the LFO's own track
    // (std::invalid_argument otherwise); MOD-11 lifts that.
    AmountId add_offset(ModulatorId source, ModulationDestination destination, double strength);
    // From -1 to +1 (MOD-2).
    void set_amount_strength(AmountId amount, double strength);
    void remove_amount(AmountId amount);

    // ---- Undo (PRJ-30) ------------------------------------------------------

    // The document as it is now. Each track and Slot that is as `previous`
    // holds it is shared with `previous` rather than copied (a Slot is found
    // by its clip's id, so Slots that only moved are shared too). Reads the
    // whole document: about as costly as copying it, though little is kept.
    [[nodiscard]] ProjectSnapshot snapshot(const ProjectSnapshot* previous = nullptr) const;

    // Puts the document back as `snapshot` holds it: the tracks, clips,
    // devices and Scenes with the ids they had then, and the next id that is
    // saved with them, so the document is the same to the byte. The folder and
    // the media services stay as they are. Ids made since the snapshot are
    // never made again while the Project is open, so an id that something
    // still holds names nothing rather than something new.
    void restore(const ProjectSnapshot& snapshot);

private:
    friend struct detail::ProjectFileAccess;

    Slot& slot(TrackId track, std::size_t scene);
    Scene& scene_at(std::size_t scene);
    TrackId add_track(TrackKind kind, std::string name);
    CvLevelDevice& cv_level_device(TrackId track, DeviceId device);
    ClockDevice& clock_device(TrackId track, DeviceId device);
    Lfo& lfo_in(ModulatorId lfo);
    ModulationAmount& amount(AmountId amount);
    AudioClip copy_of(const AudioClip& clip);
    MidiClip copy_of(const MidiClip& clip);
    MidiClip& midi_clip_in(TrackId track, std::size_t scene);
    // Stretches `clip` as an import does (AUD-20): from the tempo its file
    // states, if `metadata` has one, otherwise to the Project's tempo.
    void fit(AudioClip& clip, const FileTempo& metadata) const;
    AudioClip& clip_in(TrackId track, std::size_t scene);
    const AudioClip* loaded(const std::filesystem::path& file) const;
    // Gives a clip read from a document the audio of its file (relative to
    // the folder, or absolute), as an import does: shared with a clip that
    // already holds it, or read through the cache with its overview started.
    // Throws as the cache does if it cannot be read.
    void load_media(AudioClip& clip);
    std::shared_ptr<const WaveformOverview> start_overview(const std::filesystem::path& stored,
                                                           const std::shared_ptr<const AudioData>& audio);

    std::filesystem::path folder_;
    std::vector<Scene> scenes_;
    std::vector<Track> tracks_;
    std::vector<ModulationAmount> amounts_;
    Tempo tempo_;
    TimeSignature time_signature_;
    LaunchQuantization launch_quantization_;
    double main_volume_db_ = MixerStrip::default_volume_db;
    // A new id, never made before while the Project has been open.
    std::uint64_t new_id() noexcept;

    // The next id, saved with the document as more than any id in it; an undo
    // puts it back with the document.
    std::uint64_t next_id_ = 1;
    // The next id never made while the Project has been open, which an undo
    // does not put back: new_id() makes the larger of the two.
    std::uint64_t unmade_id_ = 1;
    MediaServices services_;
};

} // namespace evenflow::engine
