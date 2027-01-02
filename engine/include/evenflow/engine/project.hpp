// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_file.hpp>
#include <evenflow/engine/mpe_output.hpp>
#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/controller_curve.hpp>
#include <evenflow/engine/controller_mapping.hpp>
#include <evenflow/engine/colour.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/launch_mode.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/next_action.hpp>
#include <evenflow/engine/media.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/scales.hpp>
#include <evenflow/engine/groove.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/scope_settings.hpp>
#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/tempo_map.hpp>
#include <evenflow/engine/transients.hpp>
#include <evenflow/engine/tuning.hpp>
#include <evenflow/engine/waveform_overview.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace evenflow::engine {

struct DestinationCopies;

// Stable identities for tracks and clips. They never change while the
// Project is open, whatever moves, so the engine can follow a playing clip
// through edits.
enum class TrackId : std::uint64_t {};
enum class ClipId : std::uint64_t {};
enum class SceneId : std::uint64_t {};

// Thrown for an edit of what a frozen track plays: its Devices, notes and Stretch (FRZ-4). The
// Project is then unchanged.
class FrozenTrack : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

// Thrown when an edit would put a clip where it cannot go: an audio clip on a
// MIDI Track or a MIDI clip on an Audio Track (GRID-1). The Project is then
// unchanged.
class IncompatibleSlot : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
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

// Where the parts of an audio clip are in its file and in time; each as in AudioClip.
struct ClipPositions {
    std::size_t start = 0;
    std::optional<std::size_t> end{};
    std::vector<Anchor> anchors{};
    Tick start_tick = 0;
    std::optional<Tick> end_tick{};
    std::optional<Tick> loop_start{};
    std::optional<Tick> loop_length{};

    friend bool operator==(const ClipPositions&, const ClipPositions&) = default;
};

// What a clip of a frozen track plays in its own place (FRZ-1): a part of a file that the track,
// with its Devices, was rendered into. Its ticks are those of the file.
struct FrozenSound {
    std::filesystem::path file; // relative to the Project folder
    // Null while the file is missing: it is then made again (FRZ-9).
    std::shared_ptr<const AudioData> audio;
    std::vector<Anchor> anchors;
    Tempo tempo; // that it was rendered at (FRZ-5)
    Tick begin = 0;
    // Up to where it is the clip's, with its tail: it sounds until another clip begins.
    Tick end = 0;
    Tick tail = 0; // where that begins
    // In a Slot: round it goes from here to `end`, once the first pass is over (FRZ-3).
    std::optional<Tick> loop_begin{};

    friend bool operator==(const FrozenSound&, const FrozenSound&) = default;
};

// What a clip has, whichever kind it is.
struct ClipBasics {
    ClipId id{};
    // An audio clip's is at first its file's, without the extension (AUD-45).
    std::string name;
    // The clip's own launch quantization (TR-11); empty for Global, the
    // default, which follows the Project's.
    std::optional<LaunchQuantization> launch_quantization{};
    // What its Slot's launch control does (GRID-30).
    LaunchMode launch_mode = LaunchMode::trigger;
    // Takes over the time of the clip it replaces (Legato, GRID-36).
    bool legato = false;
    // By how much of what its velocity is below 127 a launch turns the clip down (GRID-81),
    // from 0 to 1.
    double velocity_to_volume = 0.0;
    // What plays after it (NEXT-1).
    NextAction next_action{};
    // An inactive clip does not play when launched (AUD-46).
    bool active = true;
    // Empty: the track's colour (AUD-45).
    std::optional<Colour> colour{};
    // For display only (AUD-47); empty: the Project's.
    std::optional<TimeSignature> time_signature{};
    // Loop (AUD-41, MID-10): a looping clip plays from its region's start to the end of the
    // loop, then loops for as long as it plays, so a start before `loop_start` is a lead-in.
    // Without `loop_start` the loop starts where the region does; without `loop_length` it
    // runs to the end of the region. Of audio, only a stretched clip can loop (AUD-12).
    bool loop = false;
    std::optional<Tick> loop_start{};
    std::optional<Tick> loop_length{};
    // Clip Automation (CLA-1), at most one for each Destination. Only in a Slot.
    std::vector<ClipAutomation> automation{};
    // For the Clip Modulation Sources of its Track (CLM-1), at most one for each.
    std::vector<ClipCurve> curves{};
    // One of the Project's (GRV-3).
    std::optional<GrooveUse> groove{};
    // Only on a frozen track.
    std::optional<FrozenSound> frozen{};

    friend bool operator==(const ClipBasics&, const ClipBasics&) = default;
};

// A place in a recorded file where the audio device lost some of what came in (REC-32).
struct RecordingGap {
    std::size_t frame = 0;  // of the file
    std::uint32_t lost = 0; // about so many frames; 0 if that is not known
    friend bool operator==(const RecordingGap&, const RecordingGap&) = default;
};

// A clip of audio in a Slot.
struct AudioClip : ClipBasics {
    // The loudest gain a clip can have, in decibels (AUD-42).
    static constexpr double max_gain_db = 24.0;
    // The most a clip is transposed, in semitones either way, and detuned, in
    // cents either way (AUD-43).
    static constexpr int max_transpose = 48;
    static constexpr double max_detune_cents = 50.0;

    // What was rendered of a frozen track: its stretcher rests while the tempo is the one that
    // it was rendered at (FRZ-5). Never in the document.
    bool stretcher_rests = false;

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
    // The transients that were found in it (AUD-51), in the same way.
    std::shared_ptr<const FoundTransients> found_transients{};
    // Which of them count, 0 to 1 (AUD-53), and the user's own changes to them: frames of the
    // file, also of a clip that plays backwards. See transients_of().
    double transient_sensitivity = 0.5;
    std::vector<std::size_t> added_transients{};
    std::vector<std::size_t> removed_transients{};

    // The part of the file that plays (AUD-40), in frames of the file at its
    // own sample rate, so it does not depend on the device's: from `start`
    // up to, not including, `end`. Without an end, to the end of the file.
    std::size_t start = 0;
    std::optional<std::size_t> end{};
    // Gain in decibels, -infinity to max_gain_db (AUD-42).
    double gain_db = 0.0;
    // Short fades where playback starts and ends inside the file (AUD-44).
    bool declick = true;

    // Stretch (AUD-10): on, the clip follows the Project tempo and its
    // positions below are musical, in ticks (AUD-11); off, it plays at its
    // own speed and `start` and `end` above are its positions. The settings
    // below are kept while Stretch is off, so turning it on again restores
    // them.
    bool stretch = false;
    StretchMode stretch_mode = StretchMode::repitch;
    SliceSettings slices{}; // kept while the mode is another (AUD-66)
    // Where the audio sits in the clip (AUD-21): at least one Anchor once the
    // clip has been stretched. Between two the audio is stretched evenly; past
    // the ends, at the speed of the nearest segment, or, with one Anchor, at
    // `source_tempo`.
    std::vector<Anchor> anchors;
    Tempo source_tempo;
    // How that tempo, or the Anchors', was found, and whether that is sure (AUD-54).
    TempoFrom tempo_from = TempoFrom::unknown;
    bool tempo_sure = true;
    // The part of a stretched clip that plays, in ticks of the clip (AUD-40):
    // from `start_tick` up to, not including, `end_tick`; without an end, to
    // where the file's audio ends.
    Tick start_tick = 0;
    std::optional<Tick> end_tick{};

    // Pitch (AUD-43): the clip's pitch is moved by `transpose` semitones and
    // `detune_cents` cents without changing its timing. It needs Stretch on
    // and Smooth (AUD-30); the values are kept, but do not sound, while
    // the clip is in Tape or unstretched. `preserve_formants` keeps the
    // timbre of voices where it is when the pitch moves.
    int transpose = 0;
    double detune_cents = 0.0;
    bool preserve_formants = false;

    // It plays backwards (TED-10, reverse.hpp): every frame above counts from the end of the
    // file. This is where all was before, for when it is turned round again.
    std::optional<ClipPositions> reversed{};

    // Where the device lost some of it as it was recorded (REC-32), until the user dismisses
    // that; also of one that plays backwards.
    std::vector<RecordingGap> gaps{};

    // Whether `transpose` and `detune_cents` sound, and may be set (AUD-30, AUD-43).
    [[nodiscard]] bool can_transpose() const noexcept
    {
        return stretch && moves_pitch_alone(stretch_mode);
    }
    // The factor the clip's frequencies are multiplied by: exactly 1 without a
    // transposition or detune.
    [[nodiscard]] double pitch_scale() const;
    // The pitch scale that sounds: 1 unless the clip can be transposed.
    [[nodiscard]] double sounding_pitch_scale() const
    {
        return can_transpose() ? pitch_scale() : 1.0;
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

// The transients of a clip (AUD-51, AUD-53), in order: those found that count at its
// Sensitivity, with the user's own changes. Frames of the file as the clip counts them, so from
// its end for one that plays backwards. None while they are still looked for, but for the
// user's own, and none if it is offline.
[[nodiscard]] std::vector<std::size_t> transients_of(const AudioClip& clip);
// The same with how strong they are; the user's own are as strong as any.
[[nodiscard]] std::vector<Transient> counted_transients(const AudioClip& clip);

// A clip of notes in a Slot of a MIDI Track (MID-1..3, MID-10). It keeps no
// link to the `.mid` file it may have been imported from, and holds its notes
// itself: they are Project data, saved in the document (MID-2).
struct MidiClip : ClipBasics {
    MidiClip() { loop = true; } // unlike audio (MID-10)

    // How long the clip is, in ticks: one bar of the Project's time signature
    // when created empty (MID-1).
    Tick length = 0;
    // The notes, in note_order(), with no two of one pitch overlapping
    // (valid_notes(), MID-3). Edits keep that true (MID-25).
    std::vector<MidiNote> notes;
    // What the controllers do in it (MID-43), at most one curve for each, in their order.
    std::vector<ControllerCurve> controllers{};
    // What its notes are edited by (NOTE-9); it changes no sound.
    std::optional<Scale> scale{};

    // The part of the clip that plays (MID-10, AUD-40), in ticks from the
    // clip's start: from `start` up to, not including, the region's end,
    // `end`, or without one the clip's length. Without a loop, the clip plays
    // from start to end and stops.
    Tick start = 0;
    std::optional<Tick> end{};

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

// A place for a clip of either kind, or for none: `->` reaches what all clips have, and must
// not be used while it is empty; audio() and midi() are null for the other kind.
class AnyClip {
public:
    AnyClip() = default;
    AnyClip(AudioClip clip) : held_(std::move(clip)) {} // NOLINT: a clip is one
    AnyClip(MidiClip clip) : held_(std::move(clip)) {}  // NOLINT

    [[nodiscard]] bool empty() const noexcept
    {
        return std::holds_alternative<std::monostate>(held_);
    }
    void reset() noexcept { held_ = std::monostate{}; }

    [[nodiscard]] AudioClip* audio() noexcept { return std::get_if<AudioClip>(&held_); }
    [[nodiscard]] const AudioClip* audio() const noexcept { return std::get_if<AudioClip>(&held_); }
    [[nodiscard]] MidiClip* midi() noexcept { return std::get_if<MidiClip>(&held_); }
    [[nodiscard]] const MidiClip* midi() const noexcept { return std::get_if<MidiClip>(&held_); }

    [[nodiscard]] bool is_audio() const noexcept { return audio() != nullptr; }
    [[nodiscard]] bool is_midi() const noexcept { return midi() != nullptr; }

    ClipBasics* operator->() noexcept { return audio() != nullptr ? static_cast<ClipBasics*>(audio()) : midi(); }
    const ClipBasics* operator->() const noexcept
    {
        return audio() != nullptr ? static_cast<const ClipBasics*>(audio()) : midi();
    }

    friend bool operator==(const AnyClip&, const AnyClip&) = default;

private:
    std::variant<std::monostate, AudioClip, MidiClip> held_;
};

// What the Project uses to read and analyse media. Both are optional; tests
// and the application pass their own.
// Opens a sound file; throws AudioFileError if it cannot be.
using SoundOpener =
    std::function<std::shared_ptr<const AudioData>(const std::filesystem::path& file)>;

struct MediaServices {
    // Where decoded audio and overviews are cached (AUD-3); null: a cache in
    // DecodeCache::default_folder(), made on the first import.
    std::shared_ptr<DecodeCache> cache{};
    // The thread that computes overviews; null: one is started on the first
    // import. A worker shared with other Projects, or one a test keeps busy,
    // goes here.
    std::shared_ptr<BackgroundWorker> worker{};
    // Which files are played from the disk; without a reader all are in memory.
    FromDisk from_disk{};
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
// An Audio Track's Slots hold audio clips and a MIDI Track's hold MIDI clips.
struct Slot {
    AnyClip clip;
    // Whether launching the Slot's Scene stops the track while the Slot is empty
    // (GRID-40). It stays as it is while a clip is in the Slot.
    bool stop_mark = true;

    [[nodiscard]] bool empty() const noexcept { return clip.empty(); }

    friend bool operator==(const Slot&, const Slot&) = default;
};

// A fade at an edge of an audio clip on the Timeline (TED-11): how long it is, in what
// TimelineClip::plays_for() counts, and how it bends, from -1 to +1, as an Amount does (MOD-4).
struct Fade {
    std::int64_t length = 0;
    double curve = 0.0;

    friend bool operator==(const Fade&, const Fade&) = default;
};

// Over how long a clip gives way to the one it touches (TED-13), with the cut in the middle.
struct Crossfade {
    enum class Shape : std::uint8_t { equal_power, equal_gain };
    Tick length = 0;
    Shape shape = Shape::equal_power;

    friend bool operator==(const Crossfade&, const Crossfade&) = default;
};

// A clip on a track's Timeline (TLN-1, TLN-2): an audio clip or a MIDI clip, as in a Slot, and
// where it is. It starts at `position`. Without a loop it plays the part of it that plays,
// once; with one it goes on for `length` ticks, whatever that is of a pass (TLN-4).
//
// Its launch settings do nothing here: they are kept for when it is copied to a Slot. An
// audio clip here has its end written down, `end` or `end_tick`, so that its length is known
// also while its file is missing.
struct TimelineClip {
    Tick position = 0;
    Tick length = 0; // counts while the loop is on; above 0
    // Of an audio clip. Together they are at most as long as it.
    Fade fade_in{};
    Fade fade_out{};
    // Into the clip after it, while the two touch; in place of the fades there.
    std::optional<Crossfade> crossfade{};
    AnyClip clip{}; // never empty
    // Of a take: a pass of the loop range that did not come to its end (TAKE-3).
    bool broken_off = false;

    [[nodiscard]] ClipId id() const noexcept { return clip->id; }
    // Whether its length is in ticks: a MIDI clip's and a stretched one's (TLN-3).
    [[nodiscard]] bool by_ticks() const noexcept 
    {
        const AudioClip* const audio = clip.audio();
        return audio == nullptr || audio->stretch;
    }
    [[nodiscard]] bool loops() const noexcept { return clip->loop; }
    // How long it plays: in ticks if by_ticks(), else in frames of its file.
    [[nodiscard]] std::int64_t plays_for() const noexcept;
    // The first tick after it in `song`, without regard to what comes next (TLN-5). A file
    // that is missing and not stretched counts as one of 48 kHz.
    [[nodiscard]] Tick end(const TempoMap& song) const noexcept;
    // Makes the fades no longer than it is: the fade in goes first.
    void limit_fades() noexcept;

    friend bool operator==(const TimelineClip&, const TimelineClip&) = default;
};

// A Group holds other tracks and sums what they put out (GRP-1). A Return sums
// what Sends bring it (SEND-1).
enum class TrackKind : std::uint8_t { audio, midi, group, return_track };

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

// Whether a track of this kind makes its sound out of that of others: it holds no
// clips and no Devices but audio effects (GRP-3, SEND-1).
[[nodiscard]] constexpr bool sums_tracks(TrackKind kind) noexcept
{
    return kind == TrackKind::group || kind == TrackKind::return_track;
}

// Where a MIDI Track sends its notes (TRK-12): a MIDI output port, named as the
// user named it in the device settings (PRJ-5), and a channel from 1 to 16.
// The ports themselves are device settings that the Project never holds. Or, in place of
// a port, the Instrument of another MIDI Track, which the notes reach on the channel
// (TRK-26); while that track has none, they go nowhere *(proposed)*.
struct MidiOutputTarget {
    static constexpr std::uint8_t min_channel = 1;
    static constexpr std::uint8_t max_channel = 16;

    std::string port = {}; // empty with a track
    std::uint8_t channel = min_channel;
    std::optional<TrackId> track = {};
    std::optional<MpeOutput> mpe = {}; // in place of the channel, at a port

    [[nodiscard]] static MidiOutputTarget to_track(TrackId track, std::uint8_t channel)
    {
        return {.port = {}, .channel = channel, .track = track};
    }

    friend bool operator==(const MidiOutputTarget&, const MidiOutputTarget&) = default;
};

// Where a track's audio goes (TRK-20): Main, or the Group it is in, by default; a
// hardware output of the audio device, by the name the user gave it in the device
// settings (IO-4), which the Project keeps whether or not the device has it now
// (TRK-22); an Audio Track, whose input it then joins (TRK-23); or nowhere, so that
// only its Sends are heard.
struct AudioOutput {
    enum class Kind : std::uint8_t { main_or_group, hardware, sends_only, track };

    Kind kind = Kind::main_or_group;
    std::string hardware; // the hardware output's name; empty for the other kinds
    TrackId track{};      // the Audio Track's; none for the other kinds

    [[nodiscard]] static AudioOutput to_hardware(std::string name)
    {
        return {.kind = Kind::hardware, .hardware = std::move(name), .track = {}};
    }
    [[nodiscard]] static AudioOutput sends_only()
    {
        return {.kind = Kind::sends_only, .hardware = {}, .track = {}};
    }
    [[nodiscard]] static AudioOutput to_track(TrackId track)
    {
        return {.kind = Kind::track, .hardware = {}, .track = track};
    }

    friend bool operator==(const AudioOutput&, const AudioOutput&) = default;
};

// A further audio output of a plugin (PLG-60): of those that do not go on through the
// plugin's own track. Its first output does, so `number` counts from 1.
struct PluginOutput {
    DeviceId device{};
    std::uint32_t number = 1;

    friend bool operator==(const PluginOutput&, const PluginOutput&) = default;
};

// When what a track takes in is heard (TRK-11, TRK-34).
enum class InputMonitor {
    // A MIDI Track's notes while it is selected or armed (TRK-35). An Audio Track's input
    // while it is armed, but not while a clip of it sounds, unless it is being recorded.
    automatic,
    on,  // always
    off, // never
};

// An Audio Track's input: the sound of another track, taken at a tap point (TRK-23), or
// a hardware input of the audio device (TRK-31); either way, the tracks whose output it is
// are added. It runs through the track's chain together with the track's clip, while
// `monitor` lets it be heard (TRK-34).
struct AudioInput {
    std::optional<TrackId> track{}; // the track it is taken from, if any
    TapPoint tap = TapPoint::after_effects;
    InputMonitor monitor = InputMonitor::on;
    // In place of the tap point: a further output of a plugin on that track (PLG-60).
    std::optional<PluginOutput> output{};
    // In place of a track: the input of the device with this name (IO-4), kept while the
    // device has none (TRK-32). Empty for none.
    std::string hardware{};
    // In place of either: Main, after its volume and without the metronome (TRK-33). It is
    // recorded, and never heard through the track.
    bool main = false;

    // Whether it is anything at all.
    [[nodiscard]] bool is_chosen() const noexcept
    {
        return track.has_value() || !hardware.empty() || main;
    }

    friend bool operator==(const AudioInput&, const AudioInput&) = default;
};

// What a MIDI Track listens to (TRK-10): a MIDI input port, named as the user
// named it in the device settings (PRJ-5), or every port whose Track switch is
// on (SYNC-4); a channel from 1 to 16, or every channel; and when.
struct MidiInputSource {
    static constexpr std::uint8_t min_channel = 1;
    static constexpr std::uint8_t max_channel = 16;

    std::optional<std::string> port = {};     // empty: all ports
    std::optional<std::uint8_t> channel = {}; // empty: all channels
    InputMonitor monitor = InputMonitor::automatic;
    // In place of a port and a channel: another MIDI Track, whose notes it takes as that
    // track sends them (TRK-26). It hears them by its monitor, but *Auto* always does
    // *(proposed)*.
    std::optional<TrackId> track = {};
    // Of those, what goes into that track's MIDI effects, in place of what they make (MFX-6).
    bool before_effects = false;

    friend bool operator==(const MidiInputSource&, const MidiInputSource&) = default;
};

// What a track sends to one Return (SEND-2), from -infinity, where it sends
// nothing, up to 0 dB (SEND-3).
struct Send {
    static constexpr double max_level_db = 0.0;

    TrackId to{};
    double level_db = -std::numeric_limits<double>::infinity();
    // Takes the track's signal after its chain, before its volume and pan,
    // rather than after both (SEND-4).
    bool pre_fader = false;

    friend bool operator==(const Send&, const Send&) = default;
};

// How much later than the others everything a track sends out leaves (TRK-30): its
// audio, its notes to hardware and its CV. A negative one is earlier. Typed in ms or
// in samples of the audio device; either way it is at most 500 ms, so in samples
// that depends on the rate *(proposed)*.
struct TrackDelay {
    enum class Unit { ms, samples };
    static constexpr double max_ms = 500.0;
    // As many as 500 ms are at the highest rate offered.
    static constexpr double max_samples = 96'000.0;

    double amount = 0.0; // a whole number of samples
    Unit unit = Unit::ms;

    // In frames at `sample_rate`, rounded, and no more than 500 ms either way.
    [[nodiscard]] std::int64_t frames(double sample_rate) const noexcept;

    friend bool operator==(const TrackDelay&, const TrackDelay&) = default;
};

// A column of the Grid: one Slot for each Scene, top to bottom (GRID-1). A
// MIDI Track holds MIDI clips and plays them through its Instrument (TRK-1), or,
// without one, out of its MIDI output if it has one (TRK-12). A Group holds no
// clips, so its Slots stay empty, and no Devices but audio effects (GRP-3); nor
// does a Return (SEND-1).
struct Track {
    TrackId id{};
    TrackKind kind = TrackKind::audio;
    // The Group the track is in, if it is in one (GRP-1). Project::tracks() has
    // a Group right before everything that it holds.
    std::optional<TrackId> group{};
    std::string name;
    std::optional<Colour> colour{};
    std::vector<Slot> slots;
    // Its clips on the Timeline, in order of position, no two at the same one (TLN-1). Only an
    // Audio Track and a MIDI Track have some, of their own kind.
    std::vector<TimelineClip> timeline{};
    // Its takes (TAKE-1), each at the time where it was played: rows of clips that are never
    // heard, the lowest row first, so that the newest take is in the last one (TAKE-4). Each is
    // in order as the Timeline is, and none is empty.
    std::vector<std::vector<TimelineClip>> takes{};
    // The track's mixer strip: volume, pan, mute and solo (MIX-1..4).
    MixerStrip mixer;
    // The track's Devices in chain order (TRK-1, TRK-2), as Project keeps them:
    // the one in a MIDI Track's Instrument position, if any, is first.
    //
    // The track's notes play that one. A plugin there makes the track's sound,
    // which passes through each plugin effect in turn on its way to the mixer
    // strip, as an Audio Track's does; on a MIDI Track without one (or with the
    // pitch and gate device, which makes no audio) the effects do not run. The
    // other kinds send CV and change neither audio nor notes (CV-21), so where
    // they stand makes no difference to the sound.
    std::vector<Device> devices;
    // A MIDI Track's output (TRK-12): empty sends its notes nowhere. A track
    // with an Instrument (a plugin or the pitch and gate device) plays that
    // instead, and keeps the output it was given for when the Instrument goes.
    // Always empty on an Audio Track.
    std::optional<MidiOutputTarget> midi_output;
    // What a MIDI Track plays live (MID-40). As constructed on an Audio Track.
    MidiInputSource midi_input;
    // The track's Modulators (LFO-1, MOD-17), in their order. Their Amounts are
    // the Project's (Project::amounts()).
    std::vector<Modulator> modulators;
    // One for each Return (SEND-2), in their order, as Project keeps them.
    std::vector<Send> sends;
    // Where its audio goes (TRK-20). A track moved into a Group or out of one keeps
    // what it was given (GRP-4).
    AudioOutput audio_output;
    // An Audio Track's input (TRK-23). As constructed on the other kinds.
    AudioInput audio_input;
    // How late or early all it sends out leaves (TRK-30).
    TrackDelay delay;
    // Whether what is recorded on it lies where it was heard through the track, and not where it
    // was played (REC-13).
    bool placed_as_heard = false;
    // Its clips play what was rendered of them, and its Devices nothing (FRZ-1).
    bool frozen = false;
    // What the user chose for Controls in Perform, in the order chosen (PRJ-43).
    std::vector<ModulationDestination> perform_controls{};
    // Of a MIDI Track, in place of the Project's (SCL-3).
    std::optional<ChosenTuning> tuning{};
    // Its Instruments, and the MIDI output it is sent to, get each note's pitch by a bend of up
    // to so many semitones (SCL-6). Without, by what the plugin has for single notes, if any.
    std::optional<double> bend_range{};
    static constexpr double least_bend_range = 1.0;
    static constexpr double most_bend_range = 96.0;
    static constexpr double usual_bend_range = 2.0;

    // The Device with this id, in its chain or in a Stack there, or null if the track
    // has none. These pointers
    // are good until the Project changes.
    [[nodiscard]] const Device* device(DeviceId wanted) const noexcept;
    // The same, if it is of the kind asked for.
    template <typename Kind>
    [[nodiscard]] const Kind* device(DeviceId wanted) const noexcept
    {
        const Device* const found = device(wanted);
        return found != nullptr ? std::get_if<Kind>(found) : nullptr;
    }
    // Every Device of one kind, in chain order, those in Stacks included
    // (for_each_device()).
    template <typename Kind>
    [[nodiscard]] std::vector<const Kind*> devices_of() const
    {
        std::vector<const Kind*> found;
        for_each_device(devices, [&found](const Device& each) {
            if (const Kind* const match = std::get_if<Kind>(&each)) {
                found.push_back(match);
            }
        });
        return found;
    }
    // What is in the Instrument position: a plugin, the pitch and gate device, or
    // an Instrument Stack; null if it is another or there is none.
    [[nodiscard]] const PluginDevice* instrument() const noexcept;
    [[nodiscard]] const PitchGateDevice* pitch_gate() const noexcept;
    [[nodiscard]] const StackDevice* instrument_stack() const noexcept;
    // Whether sound goes through its chain: always, but on a MIDI Track, which has
    // that of its Instrument or its Instrument Stack.
    [[nodiscard]] bool has_sound() const noexcept;
    // Whether it has something to record (TRK-37): a MIDI Track always, an Audio Track
    // when it has an input.
    [[nodiscard]] bool can_record() const noexcept;
    // The plugin effects, in chain order.
    [[nodiscard]] std::vector<const PluginDevice*> effects() const;

    friend bool operator==(const Track&, const Track&) = default;
};

// Calls `visit` with each file that this clip is heard from, the std::shared_ptr to its sound,
// null while it is offline, and how it is used.
enum class MediaUse : std::uint8_t {
    clip,     // the clip is made of it: without it the clip is offline (AUD-50)
    rendered, // rendered of it while its track is frozen: if it is lost it is made again (FRZ-9)
};
template <typename SomeClip, typename Visit>
void for_each_media_file_of(SomeClip& clip, Visit&& visit)
{
    if (clip.empty()) {
        return;
    }
    if (auto* const audio = clip.audio()) {
        visit(audio->file, audio->audio, MediaUse::clip);
    }
    if (auto& frozen = clip->frozen) {
        visit(frozen->file, frozen->audio, MediaUse::rendered);
    }
}

// The same for every clip of the tracks, in Slots, on the Timeline and in takes. Whoever wants the
// files of a Project goes through this, and through for_each_audio_clip() only for clips.
template <typename Tracks, typename Visit>
void for_each_media_file(Tracks& tracks, Visit&& visit)
{
    const auto of_row = [&visit](auto& row) {
        for (auto& placed : row) {
            for_each_media_file_of(placed.clip, visit);
        }
    };
    for (auto& track : tracks) {
        of_row(track.slots);
        of_row(track.timeline);
        std::ranges::for_each(track.takes, of_row);
    }
}

// Calls `visit` with each audio clip of the tracks, in Slots, on the Timeline and in takes:
// track by track, its Slots first.
template <typename Tracks, typename Visit>
void for_each_audio_clip(Tracks& tracks, Visit&& visit)
{
    for (auto& track : tracks) {
        for (auto& slot : track.slots) {
            if (slot.clip.audio()) {
                visit(*slot.clip.audio());
            }
        }
        const auto of_row = [&visit](auto& row) {
            for (auto& placed : row) {
                if (placed.clip.audio()) {
                    visit(*placed.clip.audio());
                }
            }
        };
        of_row(track.timeline);
        std::ranges::for_each(track.takes, of_row);
    }
}

// Calls `visit` with the Modulators of the track, and with those of each Stack in its
// chain, to any depth: visit(modulators, stack), with no `stack` for the track's own.
template <typename OfTrack, typename Visit>
void for_each_modulators(OfTrack& track, Visit&& visit)
{
    visit(track.modulators, std::optional<DeviceId>{});
    for_each_device(track.devices, [&visit](auto& device) {
        if (auto* const stack = std::get_if<StackDevice>(&device)) {
            visit(stack->modulators, std::optional<DeviceId>{stack->id});
        }
    });
}

// What a Modulator belongs to (MOD-17): a track, Main included, a Stack, or neither, for
// the Project itself.
struct ModulatorOwner {
    std::optional<TrackId> track{};
    // Which is enough to find it; Project::modulator_owner() gives its track too.
    std::optional<DeviceId> stack{};

    constexpr ModulatorOwner() = default;
    constexpr ModulatorOwner(std::nullopt_t) {}
    constexpr ModulatorOwner(TrackId on) : track(on) {}
    constexpr ModulatorOwner(std::optional<TrackId> on) : track(on) {}
    constexpr ModulatorOwner(DeviceId in) : stack(in) {}

    friend bool operator==(const ModulatorOwner&, const ModulatorOwner&) = default;
};

// Main's id (MIX-7), which no track has: ids start at 1. It names Main where a
// Device is concerned (Project::add_device() and so on) and nowhere else.
inline constexpr TrackId main_track{0};
// Whether a Device is an audio effect: nothing else goes on a Group (GRP-3), a
// Return (SEND-1) or Main (MIX-7).
[[nodiscard]] bool is_audio_effect(const Device& device) noexcept;

// A row of the Grid (GRID-12). Its number is its position.
struct Scene {
    SceneId id{};
    std::string name; // may be empty
    std::optional<Colour> colour{};
    // Those it sets as its clips start (GRID-45); without one, it leaves that as it is.
    std::optional<Tempo> tempo{};
    std::optional<TimeSignature> time_signature{};
    // A new Scene's, off: four bars after it starts (NEXT-11).
    static constexpr NextAction default_next_action{.fixed = true};
    NextAction next_action = default_next_action;

    friend bool operator==(const Scene&, const Scene&) = default;
};

enum class PlaceId : std::uint64_t {};

// A named point of the Timeline to go to (TLN-14).
struct Place {
    PlaceId id{};
    Tick at = 0; // from 0 on; no two are on one tick
    std::string name; // may be empty
    std::optional<Colour> colour{};
    bool stops = false; // *Stop here*: playing ends as it is reached (TLN-17)

    friend bool operator==(const Place&, const Place&) = default;
};

// A clip and where it is: its track, its Scene or the Timeline, and itself, of one kind or
// the other.
struct ClipPlace {
    TrackId track{};
    std::size_t scene = 0; // if it is in a Slot
    const TimelineClip* timeline = nullptr; // else
    const AudioClip* audio = nullptr; // or:
    const MidiClip* midi = nullptr;

    // What it has, whichever kind it is.
    [[nodiscard]] const ClipBasics& basics() const noexcept
    {
        return midi != nullptr ? static_cast<const ClipBasics&>(*midi) : *audio;
    }
    [[nodiscard]] ClipId id() const noexcept { return basics().id; }
};

// Where a take is, for find_take().
struct TakePlace {
    TrackId track{};
    std::size_t row = 0; // counted from the lowest
    const TimelineClip* take = nullptr;
};

// What an undo puts back, all but the tracks, which a snapshot keeps in parts. A new field of the
// document belongs here, and is then in every snapshot, and compared; or it is a member of Project,
// if an undo is to leave it alone.
struct ProjectContents {
    std::vector<Scene> scenes{};
    Track main{};
    std::vector<Modulator> modulators{}; // the Project's own
    std::vector<ModulationAmount> amounts{};
    std::vector<ControllerMapping> controller_mappings{};
    std::vector<PadMapping> pad_mappings{};
    std::vector<SwitchMapping> switch_mappings{};
    std::vector<NotesCable> notes_cables{};
    std::vector<AutomationLane> lanes{};
    TempoMap tempo_map{};
    LoopRange loop_range{};
    Crossfader crossfader{};
    std::vector<Groove> grooves{};
    double groove_amount = 1.0;
    ChosenTuning tuning{};
    std::vector<Place> places{}; // by their ticks
    LaunchQuantization launch_quantization{};
    double cv_limit = cv_default_limit; // TOOL-42
    std::optional<Scale> scale{};       // NOTE-9
    bool next_actions = true;
    // Saved with the document as more than any id in it.
    std::uint64_t next_id = 1;

    friend bool operator==(const ProjectContents&, const ProjectContents&) = default;
};

class Project;

// The document of a Project at one moment, kept for undo (PRJ-30): its tracks,
// with their Slots and devices, its Scenes, its tempo, time signature, launch
// quantization, Main's volume and effects, and its next id; not its folder or its media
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
    // Whether `now` differs from this by no more than what a graph takes while it plays
    // (Project::take_mixer_from()) and, in a song that does not change it, the tempo. What the
    // two share is not looked at.
    [[nodiscard]] bool same_but_for_mixer(const ProjectSnapshot& now) const;

    // About how many bytes of memory this snapshot holds that `other` does not
    // share with it: what keeping both costs over keeping `other` alone.
    // Counts the tracks, Slots, clips, notes and names, not the audio.
    [[nodiscard]] std::size_t bytes_beyond(const ProjectSnapshot& other) const;

    [[nodiscard]] Tempo tempo() const noexcept { return contents_.tempo_map.tempos().front().tempo; }
    [[nodiscard]] TimeSignature time_signature() const noexcept
    {
        return contents_.tempo_map.signatures().front().signature;
    }
    // As the function of that name does for tracks.
    template <typename Visit> void for_each_media_file(Visit&& visit) const
    {
        for (const std::shared_ptr<const TrackPart>& track : tracks_) {
            for (const std::shared_ptr<const Slot>& slot : track->slots) {
                if (slot != nullptr) {
                    for_each_media_file_of(slot->clip, visit);
                }
            }
            for (const auto* const clips : {&track->timeline, &track->takes}) {
                for (const std::shared_ptr<const TimelineClip>& clip : *clips) {
                    for_each_media_file_of(clip->clip, visit);
                }
            }
        }
    }
    // The same document but for these, which a Scene that starts sets without an edit
    // (GRID-46).
    [[nodiscard]] ProjectSnapshot with_tempo(Tempo tempo) const;
    [[nodiscard]] ProjectSnapshot with_time_signature(TimeSignature signature) const;

private:
    friend class Project;

    // A track without its Slots, its Timeline and its takes, and those, each clip shared.
    struct TrackPart {
        Track head;
        std::vector<std::shared_ptr<const Slot>> slots;
        std::vector<std::shared_ptr<const TimelineClip>> timeline;
        std::vector<std::shared_ptr<const TimelineClip>> takes; // row after row
        std::vector<std::size_t> take_rows;                     // how many each row has
    };

    ProjectContents contents_;
    std::vector<std::shared_ptr<const TrackPart>> tracks_;
};

// How it is recorded (REC-19, REC-21, REC-25).
struct RecordSettings {
    static constexpr std::array<int, 4> count_ins{0, 1, 2, 4};
    static constexpr std::array<int, 6> slot_lengths{0, 1, 2, 4, 8, 16};

    int count_in = 0;     // in bars: one of count_ins
    bool punches = false; // only what lies inside the loop range
    bool adds_notes = false;
    int slot_bars = 0; // of a recording into a Slot (GRID-73): one of slot_lengths, 0 for Open

    friend constexpr bool operator==(const RecordSettings&, const RecordSettings&) = default;
};

namespace detail {
// How project_file.cpp reads a document into a Project (PRJ-2).
struct ProjectFileAccess;
} // namespace detail

// A file that a part of a track was rendered into (freeze.hpp), and what plays it: a clip in a
// Slot, or without one those on the Timeline.
struct RenderedPart {
    std::filesystem::path file; // where it is; from tick 0 on
    std::optional<ClipId> in_slot{};
    Tick length = 0; // without the tail
    std::optional<Tick> loop_begin{};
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
                     std::size_t scene_count = default_scene_count,
                     MediaServices services = {});

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }
    [[nodiscard]] std::size_t scene_count() const noexcept { return contents_.scenes.size(); }
    // Top to bottom.
    [[nodiscard]] const std::vector<Scene>& scenes() const noexcept { return contents_.scenes; }
    // Left to right: the Returns come after all the others (SEND-1).
    [[nodiscard]] const std::vector<Track>& tracks() const noexcept { return tracks_; }
    // The position of the first Return; tracks().size() without any.
    [[nodiscard]] std::size_t first_return() const noexcept;
    // Throws std::out_of_range if there is no such track.
    [[nodiscard]] const Track& track(TrackId id) const;

    // The Project's tempo (TR-4), 120 BPM until set. The Transport plays the
    // tempo it is given; this is the value saved with the Project, which the
    // app hands to the Transport when the Project opens.
    // It is the first of the tempo changes (TMP-1).
    [[nodiscard]] Tempo tempo() const noexcept { return contents_.tempo_map.tempos().front().tempo; }
    void set_tempo(Tempo tempo);

    // The tempo and the time signature all through the Timeline (TMP-1, TMP-8).
    [[nodiscard]] const TempoMap& tempo_map() const noexcept { return contents_.tempo_map; }
    // Throw std::invalid_argument for those that changes_refusal() refuses. Everything stays
    // at its tick (TMP-4).
    void set_tempo_changes(std::vector<TempoChange> changes);
    void set_signature_changes(std::vector<SignatureChange> changes);

    // The Project's time signature (TR-5), 4/4 until set: the first of its changes. The engine plays
    // it once handed the Project with Engine::update().
    [[nodiscard]] TimeSignature time_signature() const noexcept
    {
        return contents_.tempo_map.signatures().front().signature;
    }
    // Throws std::invalid_argument unless the signature is valid
    // (TimeSignature::valid()); the Project is then unchanged.
    void set_time_signature(TimeSignature signature);

    // The loop range (TR-18), the first four bars of 4/4 until set, and whether it is on.
    // The switch is saved, but an undo leaves it as it is.
    [[nodiscard]] const LoopRange& loop_range() const noexcept { return contents_.loop_range; }
    [[nodiscard]] bool loops() const noexcept { return loops_; }
    // Throws std::invalid_argument unless the range is valid (LoopRange::valid()).
    void set_loop_range(const LoopRange& range);
    void set_loops(bool on) noexcept { loops_ = on; }

    // The places of the Timeline (TLN-14), from its start on. To add or move one throws
    // std::invalid_argument for a tick below 0 or one that has a place already, and each of the
    // others std::out_of_range if there is no such place.
    [[nodiscard]] const std::vector<Place>& places() const noexcept { return contents_.places; }
    [[nodiscard]] const Place* place(PlaceId id) const noexcept;
    [[nodiscard]] const Place* place_at(Tick tick) const noexcept;
    PlaceId add_place(Tick at, std::string name);
    void move_place(PlaceId id, Tick to);
    void rename_place(PlaceId id, std::string name);
    void set_place_colour(PlaceId id, std::optional<Colour> colour);
    void set_place_stops(PlaceId id, bool stops);
    void remove_place(PlaceId id);

    // How it is recorded, which is saved and which an undo leaves as it is (PRJ-48).
    [[nodiscard]] const RecordSettings& record_settings() const noexcept
    {
        return record_settings_;
    }
    void set_record_settings(const RecordSettings& settings) noexcept
    {
        record_settings_ = settings;
    }

    // What the Scope is set to (TOOL-65), which is saved, and which an undo leaves as it is.
    [[nodiscard]] const ScopeGroups& scope() const noexcept { return scope_; }
    void set_scope(ScopeGroups groups) noexcept { scope_ = std::move(groups); }
    // Whether the Project has such a signal. A Hardware CV out is of the computer.
    [[nodiscard]] bool has_signal(const ScopeSignal& signal) const noexcept;

    // Where all CV stops, that many volts above and below 0 (TOOL-42): from 5 to 100 V, or
    // set_cv_limit() throws std::invalid_argument.
    [[nodiscard]] double cv_limit() const noexcept { return contents_.cv_limit; }
    void set_cv_limit(double volts);
    // The scale that new clips of notes take over, or none (NOTE-9). Throws
    // std::invalid_argument for one that is not valid().
    [[nodiscard]] const std::optional<Scale>& scale() const noexcept { return contents_.scale; }
    void set_scale(const std::optional<Scale>& scale);

    // The global launch quantization (TR-10), one bar until set.
    [[nodiscard]] LaunchQuantization launch_quantization() const noexcept
    {
        return contents_.launch_quantization;
    }
    void set_launch_quantization(LaunchQuantization quantization) noexcept
    {
        contents_.launch_quantization = quantization;
    }

    // Whether Next Actions happen at all (NEXT-9); on until set.
    [[nodiscard]] bool next_actions() const noexcept { return contents_.next_actions; }
    void set_next_actions(bool on) noexcept { contents_.next_actions = on; }

    // Where the clip is now; empty if there is none with that id. What it points to is good
    // until the next edit.
    [[nodiscard]] std::optional<ClipPlace> find_clip(ClipId id) const;
    // The clip in the Slot of `track` in Scene `scene`. Throws std::out_of_range if there is
    // no such track or Scene, and std::invalid_argument if the Slot is empty.
    [[nodiscard]] ClipId clip_at(TrackId track, std::size_t scene) const;

    // ---- The Timeline (TLN-1 to TLN-5) ---------------------------------------

    // A clip from a Slot or the Timeline as it would be on the Timeline, at position 0, to be
    // kept for place_clip() or put_in_slot(). From a Slot it is as long as one pass of what it
    // plays (TED-19). Throws std::out_of_range if there is no such clip, and
    // std::invalid_argument for one whose length is not known because its file is missing.
    [[nodiscard]] TimelineClip as_on_timeline(ClipId clip) const;
    // Puts such a clip into a Slot, with an id of its own, in place of any clip there (TED-19).
    // It plays the same part, round its loop if it has one, and has the launch settings it had
    // in a Slot before (TLN-2). Throws std::out_of_range and IncompatibleSlot.
    ClipId put_in_slot(TrackId track, std::size_t scene, const TimelineClip& clip);
    // The id for a clip that is recorded into a Slot (GRID-72): no other gets it. No change of
    // the Project. put_recorded() then puts it there, into an empty Slot. That throws
    // std::out_of_range, IncompatibleSlot, and std::invalid_argument for a Slot with a clip.
    [[nodiscard]] ClipId reserve_clip_id() noexcept;
    void put_recorded(TrackId track, std::size_t scene, ClipId id, AnyClip clip);
    // Makes an empty MIDI clip on the Timeline of a MIDI Track, which makes room for itself
    // (TED-18). Throws std::invalid_argument for a position below 0 or no length.
    ClipId create_midi_clip_at(TrackId track, Tick position, Tick length);
    // Read a file as import_audio_clip() and import_midi_file() do, into clips for
    // place_clip() that are nowhere yet. They throw what those throw for the file.
    [[nodiscard]] TimelineClip read_audio_clip(const std::filesystem::path& file,
                                               bool fit_to_tempo, MediaStorage storage);
    // A clip for place_clip() of a file that was recorded into the media folder: `stored` is
    // relative to the Project's. Without `audio` it is one whose file is not looked for yet.
    [[nodiscard]] TimelineClip recorded_clip(const std::filesystem::path& stored,
                                             std::shared_ptr<const AudioData> audio);
    [[nodiscard]] std::vector<TimelineClip>
    read_midi_clips(const std::filesystem::path& file,
                    MidiFileNotes notes = MidiFileNotes::plain);

    // Edits that make room for themselves (TED-3 to TED-7). What a clip is put onto gives way
    // to it: a clip covered whole goes, one covered in part is trimmed, and one covered in
    // its middle becomes two (TED-4). Each throws std::out_of_range if a clip or track is not
    // there, and then changes nothing.
    struct ClipMove {
        ClipId clip{};
        TrackId track{};
        Tick position = 0;
    };
    // Moves clips of the Timeline together, or with `copy` puts copies there, and returns
    // the ids they have there, in the order given. They are taken out before room is made,
    // so they never cut each other where they were. Throws IncompatibleSlot if a track does
    // not take clips of the kind, and std::invalid_argument for a position below 0.
    std::vector<ClipId> move_clips(const std::vector<ClipMove>& moves, bool copy = false);
    // Puts a clip that was kept by hand, as Cut and Copy do, on a Timeline, with an id of its
    // own. Throws as move_clips() does.
    ClipId place_clip(TrackId track, TimelineClip clip, Tick position);
    // Takes what is from `from` up to `to` out of a track's Timeline.
    void clear_timeline(TrackId track, Tick from, Tick to);
    // Puts `length` ticks with nothing in them at `at` on every track (TED-16). What is from
    // there on comes later, a clip across it is cut in two, and the loop range moves along or
    // gets longer. Throws std::invalid_argument for a place or a length below 0. The automation
    // moves with insert_automation_time() (automation_span.hpp).
    void insert_time(Tick at, Tick length);
    // Takes the time from `from` up to `to` out of every track, with what is in it; what is
    // after it comes sooner. The loop range stays as long as it has to be, at least.
    void remove_time(Tick from, Tick to);
    // Cuts a clip in two at `at`, and returns the second, which goes on where the first now
    // ends: that is not heard (TLN-8). None if `at` is not inside the clip.
    std::optional<ClipId> split_clip(ClipId clip, Tick at);
    // Moves the edges of a clip, as far as there is something to play and up to the clips
    // beside it. What it plays stays where it is in time. Does nothing if none would be left.
    void trim_clip(ClipId clip, Tick start, Tick end);
    // Sets a fade of an audio clip on the Timeline (TED-11), as long as the clip and its other
    // fade let it be. It takes the place of a crossfade there. Throws std::out_of_range for
    // another clip, and std::invalid_argument for a length below 0 or a curve out of range.
    void set_clip_fade_in(ClipId clip, const Fade& fade);
    void set_clip_fade_out(ClipId clip, const Fade& fade);
    // Sets the crossfade from this clip to the next one, or takes it away; the fades there go
    // (TED-13). Throws std::invalid_argument where no audio clip touches its end, or for a
    // length of 0 or less.
    void set_crossfade(ClipId clip, const std::optional<Crossfade>& crossfade);
    // Moves what a clip plays under its edges, `by` ticks later.
    void slip_clip(ClipId clip, Tick by);

    // ---- Takes (TAKE-1 to TAKE-12) ------------------------------------------
    //
    // A take is no clip to the edits that go by a ClipId, and find_clip() does not find it.

    // Empty if there is no take with that id. Good until the next edit.
    [[nodiscard]] std::optional<TakePlace> find_take(ClipId take) const;
    // Adds takes that belong together, none over another, each at its position and with an id of
    // its own. They go into the uppermost row, or above it if one of them would be over a take
    // there (TAKE-4). Throws std::out_of_range and IncompatibleSlot.
    std::vector<ClipId> add_takes(TrackId track, std::vector<TimelineClip> takes);
    // Makes takes of what the track has from `from` up to `to`, before that gives way to a
    // recording. What a take there has already, and a clip without a note, makes none.
    void keep_as_takes(TrackId track, Tick from, Tick to);
    // *Use* (TAKE-5): puts the part of the take from `from` up to `to` on its track, which makes
    // room for it, with a crossfade where it meets other audio (TAKE-6). None if the take has
    // nothing there. Throws std::out_of_range if there is no such take.
    std::optional<ClipId> use_take(ClipId take, Tick from, Tick to);
    // How long those crossfades are, in seconds.
    static constexpr double use_crossfade = 0.01;
    // Edits of a take itself (TAKE-10). They throw std::out_of_range if there is none with that
    // id. A row without a take goes.
    void set_take_name(ClipId take, std::string name);
    void set_take_colour(ClipId take, std::optional<Colour> colour);
    void remove_take(ClipId take);
    // Those of which the track uses nothing; how many went.
    std::size_t remove_unused_takes(TrackId track);
    // Puts the takes of a row in place of the track's clips, with the ids that they have: for a
    // copy of the Project that is only listened to (TAKE-8).
    void play_takes(TrackId track, std::size_t row);

    // Takes the clip away, from a Slot or the Timeline. Throws std::out_of_range if there is
    // none with that id.
    void remove_clip(ClipId clip);

    // Every edit of a clip goes by its id, wherever the clip is, and throws
    // std::out_of_range if there is none with that id.

    // The launch quantization of an audio or MIDI clip (TR-11): empty for Global.
    void set_clip_launch_quantization(ClipId id, std::optional<LaunchQuantization> quantization);
    // Its launch mode (GRID-30).
    void set_clip_launch_mode(ClipId id, LaunchMode mode);
    // Legato (GRID-36).
    void set_clip_legato(ClipId id, bool legato);
    // From 0 to 1; throws std::invalid_argument for anything else (GRID-81).
    void set_clip_velocity_to_volume(ClipId id, double share);
    // Its Next Action (NEXT-1). Throws std::invalid_argument unless it is valid().
    void set_clip_next_action(ClipId id, const NextAction& action);
    // The stop mark of a Slot (GRID-40). Throws std::out_of_range if there is no such track
    // or Scene.
    void set_stop_mark(TrackId track, std::size_t scene, bool on);

    // Properties of an audio clip. All throw std::invalid_argument for a MIDI clip or if
    // the value is not valid (the clip is then unchanged). Engine::update() hands them to the
    // engine; a playing clip takes them up within one block without a click
    // (AUD-48).
    //
    // The region (AUD-40) of an unstretched clip, in frames of the file:
    // `start` must be before `end`, and `end` no later than the file's
    // length; an empty `end` is the file's end.
    void set_clip_region(ClipId id, std::size_t start, std::optional<std::size_t> end);
    // Stretch on or off (AUD-10). Turning it on for a clip with no Anchors
    // yet fits it as an import does (AUD-20), to the Project's tempo and time
    // signature. Turning it off ends the clip's loop (AUD-12).
    void set_clip_stretch(ClipId id, bool stretch);
    // Fits a stretched clip to its tempo anew, as an import does (AUD-58), with the transients
    // that count for it now. Its region and its loop go back to all of the file. False if it is
    // still being listened to. Throws std::invalid_argument for one that is not stretched.
    bool find_tempo_again(ClipId id);
    // Sets an Anchor on each bar of a stretched clip, or on each beat, that its transients tell
    // (AUD-57), in place of those it has. The music stays where it is, to the nearest beat.
    // False, changing nothing, if they do not tell two.
    enum class Follow : std::uint8_t { bars, beats };
    bool follow_beats(ClipId id, Follow follow);
    // Frames of a clip, from `first` and up to `last`.
    struct Frames {
        std::size_t first = 0;
        std::size_t last = std::numeric_limits<std::size_t>::max();
    };
    // Sets an Anchor on each transient of a stretched clip in `part` where it is now, so that
    // nothing is heard to change (AUD-59); none right beside one that is there. How many came.
    std::size_t set_anchors_on_transients(ClipId id, Frames part);
    // Moves each transient of a stretched clip in `part` towards the step of the grid nearest
    // to it, `strength` (0 to 1) of the way (AUD-60). Of several that are nearest to the same
    // step the nearest moves. What is between is stretched evenly. One that would come out at
    // the clip's end or before its start stays. How many are on their way now, those that were
    // there already included; with a strength of 0 nothing changes.
    std::size_t quantize_transients(ClipId id, Tick step, double strength, Frames part);
    void set_clip_stretch_mode(ClipId id, StretchMode mode);
    // Throws std::invalid_argument for a length outside its range.
    void set_clip_slices(ClipId id, const SliceSettings& slices);
    // Transposes by `semitones` (AUD-43), within AudioClip::max_transpose
    // either way. Throws std::invalid_argument outside that, or if the clip is
    // not stretched in Smooth (AUD-30).
    void set_clip_transpose(ClipId id, int semitones);
    // Detunes by `cents`, within AudioClip::max_detune_cents either way; same
    // requirements.
    void set_clip_detune_cents(ClipId id, double cents);
    void set_clip_preserve_formants(ClipId id, bool preserve);
    // Replaces the Anchors (AUD-21, AUD-26): see valid_anchors(). The clip's
    // region and loop stay where they are in ticks.
    void set_clip_anchors(ClipId id, std::vector<Anchor> anchors);
    // The speed of a clip with one Anchor (AUD-23); with more, the Anchors
    // give the speed and this is only kept in step with them.
    void set_clip_source_tempo(ClipId id, Tempo tempo);
    // The region of a stretched clip in ticks (AUD-11, AUD-40): `start` must
    // be before `end`; an empty `end` is where the audio ends.
    void set_clip_tick_region(ClipId id, Tick start, std::optional<Tick> end);
    // Loop on or off, with a loop start and length in ticks (AUD-41); empty
    // is the clip's whole region. Throws unless the clip is stretched, when
    // turning the loop on (AUD-12), and unless `length` is positive.
    void set_clip_loop(ClipId id, bool loop,
                       std::optional<Tick> loop_start = std::nullopt,
                       std::optional<Tick> loop_length = std::nullopt);
    // -infinity up to AudioClip::max_gain_db (AUD-42).
    void set_clip_gain_db(ClipId id, double gain_db);
    void set_clip_declick(ClipId id, bool declick);
    // Turns an audio clip round (TED-10): see reverse(). Throws std::invalid_argument if it is
    // offline.
    void reverse_clip(ClipId id);
    // This and the three after it are for a clip of either kind.
    void set_clip_active(ClipId id, bool active);
    // Never renames the file (AUD-45).
    void set_clip_name(ClipId id, std::string name);
    void set_clip_colour(ClipId id, std::optional<Colour> colour);
    void set_clip_time_signature(ClipId id, std::optional<TimeSignature> signature);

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
    // Where a track's audio goes (TRK-20). Throws std::out_of_range for a track there
    // is not, and std::invalid_argument for a hardware output without a name, for a
    // track that is no Audio Track or the track itself, and for an output that would
    // close a loop (TRK-27).
    void set_track_output(TrackId track, AudioOutput output);
    // An Audio Track's input (TRK-23): the sound of `from` at `tap`, or none. Throws
    // std::out_of_range for a track there is not, and std::invalid_argument where
    // `track` is no Audio Track, `from` is the track itself, or it would close a loop.
    void set_track_input(TrackId track, std::optional<TrackId> from,
                         TapPoint tap = TapPoint::after_effects);
    // The same, of a further output of a plugin on the track `from` (PLG-60). Throws
    // std::out_of_range too for a device that is not on `from`, and
    // std::invalid_argument for one that is no plugin and for an output's number 0.
    // Whether the plugin has such an output is not known here: one that it does not
    // have is silent.
    void set_track_input(TrackId track, TrackId from, PluginOutput output);
    // The same, of the audio device's input `name` (TRK-31), whether or not the device has
    // it. Its monitor starts at *Auto*, and at *On* again where another kind of input takes its
    // place (TRK-34). Throws std::invalid_argument for an empty name too.
    void set_hardware_input(TrackId track, std::string name);
    // The same, of Main (TRK-33).
    void set_main_input(TrackId track);
    // A track's delay (TRK-30), clamped to its limits; in samples, rounded to a
    // whole number. Throws std::invalid_argument for NaN and std::out_of_range
    // if there is no such track.
    void set_track_delay(TrackId track, TrackDelay delay);
    // Whether a recording lies where it was heard (REC-13). Throws std::out_of_range if there
    // is no such track and std::invalid_argument for a Group or a Return, which record nothing.
    void set_placed_as_heard(TrackId track, bool as_heard);
    // When an Audio Track's input is heard (TRK-34). Throws as set_track_input().
    void set_input_monitor(TrackId track, InputMonitor monitor);
    // The loop that `output` would close (TRK-27), as the tracks whose sound would go
    // round it, from `track` on; empty if none. Only Sends may close loops (SEND-6),
    // so they are not followed. Throws std::out_of_range for a track there is not.
    [[nodiscard]] std::vector<TrackId> loop_of_output(TrackId track,
                                                      const AudioOutput& output) const;
    // The same of an input of `track` that takes the sound of `from`: from `from` on.
    [[nodiscard]] std::vector<TrackId> loop_of_input(TrackId track, TrackId from) const;
    // Whether a Return stays heard while other tracks are soloed (MIX-13). Throws
    // std::out_of_range for a track there is not and std::invalid_argument for one
    // that is not a Return.
    void set_solo_safe(TrackId track, bool solo_safe);
    // Whether any track is soloed.
    [[nodiscard]] bool any_solo() const noexcept;

    // The Send of `track` to the Return `to` (SEND-2). Throws std::out_of_range
    // if there is none, as the next two do.
    [[nodiscard]] const Send& send(TrackId track, TrackId to) const;
    // Its level in dB, clamped to at most 0 dB (SEND-3). Throws
    // std::invalid_argument for NaN; the Project is then unchanged.
    void set_send_level(TrackId track, TrackId to, double level_db);
    void set_send_pre_fader(TrackId track, TrackId to, bool pre_fader);

    // Main (MIX-7), which every track's output reaches last: its `id` is
    // `main_track`, its `mixer` holds its volume, and its `devices` are the
    // audio effects that the sum of the tracks goes through before that volume.
    // It is none of tracks(), and nothing else of it is ever set.
    [[nodiscard]] const Track& main() const noexcept { return contents_.main; }
    // The track with this Device in its chain, or Main; null if none has it.
    [[nodiscard]] const Track* track_with(DeviceId device) const noexcept;
    // Main's volume in dB, 0 dB until set; limited as a track's.
    [[nodiscard]] double main_volume_db() const noexcept { return contents_.main.mixer.volume_db; }
    void set_main_volume(double volume_db);

    // Main's crossfader (XFD-1, XFD-2), clamped; and the side that a track, Group or Return is
    // on. Throws std::invalid_argument for NaN and std::out_of_range for a track there is not.
    [[nodiscard]] const Crossfader& crossfader() const noexcept { return contents_.crossfader; }
    void set_crossfader(double position);
    void set_crossfade_curve(CrossfadeCurve curve) noexcept { contents_.crossfader.curve = curve; }

    // ---- Tunings (SCL-3) -----------------------------------------------------------------

    // That of the Project, and with a MIDI Track's own in its place.
    [[nodiscard]] const ChosenTuning& tuning() const noexcept { return contents_.tuning; }
    [[nodiscard]] const ChosenTuning& tuning_of(const Track& track) const noexcept
    {
        return track.tuning ? *track.tuning : contents_.tuning;
    }
    void set_tuning(ChosenTuning tuning) noexcept { contents_.tuning = std::move(tuning); }
    // None: as the Project. Throws std::invalid_argument for a track that has no notes, and
    // std::out_of_range for one there is not.
    void set_track_tuning(TrackId track, std::optional<ChosenTuning> tuning);
    // By pitch bend, held to its range in semitones, or none. Throws as set_track_tuning().
    void set_track_bend_range(TrackId track, std::optional<double> semitones);

    // ---- Grooves (GRV-2 to GRV-5) ------------------------------------------------------

    // Those that were copied into the Project to be used, in the order they came.
    [[nodiscard]] const std::vector<Groove>& grooves() const noexcept { return contents_.grooves; }
    [[nodiscard]] const Groove* groove(GrooveId id) const noexcept;
    // Copies one in, and gives its id; that of one that is there already if they are alike but
    // for that. Throws std::invalid_argument for one that is not valid().
    GrooveId add_groove(Groove groove);
    // How many clips have it, in Slots, on the Timeline and among the takes.
    [[nodiscard]] std::size_t clips_with_groove(GrooveId id) const;
    // Takes one away, from the clips that have it too. Throws FrozenTrack where one of a frozen
    // track plays with it.
    void remove_groove(GrooveId id);
    // How a clip has one, or none. Throws std::invalid_argument for a groove that is not there
    // or a use that is not valid(), and std::out_of_range if there is no such clip.
    void set_clip_groove(ClipId id, const std::optional<GrooveUse>& use);
    // Scales the timing of all, from groove_least_amount to groove_most_amount.
    [[nodiscard]] double groove_amount() const noexcept { return contents_.groove_amount; }
    void set_groove_amount(double amount);
    // Puts what the clip has where its groove has it heard, and takes the groove away (GRV-5):
    // the notes of a MIDI clip, what is random as at one time through, and the transients of a
    // stretched audio clip, as Anchors (GRV-6). Throws std::invalid_argument for a clip that
    // has no groove, or whose transients are not known. `heard_amount` is that of the Project
    // where something moves it; its own without.
    void write_groove(ClipId id, std::optional<double> heard_amount = std::nullopt);
    // A groove from the clip (GRV-2), against a grid of `step`: from the notes that play, or
    // from the transients of a stretched audio clip where they are now, which have no velocity.
    // It is not in the Project yet. Throws std::invalid_argument for a clip with nothing to
    // take, and as groove_of() does.
    [[nodiscard]] Groove groove_from_clip(ClipId id, Tick step, std::string name) const;
    // Where in a clip its groove begins (GRV-7): the clip's start in a Slot, and on the
    // Timeline where bar 1 would be.
    [[nodiscard]] Tick groove_begins(ClipId id) const;
    void set_crossfade_side(TrackId track, CrossfadeSide side);

    // Takes every mixer setting from `other`: each track's strip and Sends (for
    // the tracks both have, matched by id) and Main's volume; and the settings of
    // the effects that come with Evenflow and the gains of sidechains, and the
    // Layer Selectors and Macros of Stacks, which move alike. Allocates at most for the other
    // state of an effect that was never in it (DEV-1), so
    // the engine can keep a copy of the Project in step with update_mixer().
    void take_mixer_from(const Project& other);

    // Adds an Audio Track with an empty Slot for each Scene, after the others
    // but before the Returns.
    TrackId add_audio_track(std::string name);
    // Adds a MIDI Track the same way. It takes MIDI clips and no audio clips.
    TrackId add_midi_track(std::string name);
    // Adds a Group that holds nothing yet the same way (GRP-1).
    TrackId add_group(std::string name);
    // Adds a Return after the others, and a Send to it, at -infinity, on every
    // track and Return (SEND-2).
    TrackId add_return(std::string name);

    // Puts the tracks, in the order they have, into `group`, or into none: before
    // `before`, which is directly in it, or after everything there. A track
    // that is in another of them stays in it. One that is no Return stays before
    // them all. Throws std::out_of_range for a track that does not exist, and
    // std::invalid_argument if `group` is not a Group, is one of the tracks or is in one, for
    // a Return, which is in no Group (SEND-1), where a track's sound would then come back to it
    // (TRK-27), and if `before` is elsewhere, or is no Return and one of the tracks is.
    void place_tracks(const std::vector<TrackId>& tracks, std::optional<TrackId> group,
                      std::optional<TrackId> before);
    // Puts the tracks into a new Group where the first of them is (GRP-2), as
    // place_tracks() does; returns its id. Throws std::out_of_range for a track
    // that does not exist, and std::invalid_argument for no tracks or a Return.
    TrackId group_tracks(const std::vector<TrackId>& tracks, std::string name);
    // Removes the Group alone, and leaves what it holds in its place (GRP-2). The
    // inputs that took its sound take none. Throws std::out_of_range for a track that
    // does not exist, and std::invalid_argument for one that is not a Group.
    void ungroup(TrackId group);

    // Whether a Group is folded: shown without what it holds (GRP-5). It is
    // saved with the Project, and is no part of what snapshot() keeps: how the
    // Project is looked at is nothing to undo. Setting it throws
    // std::out_of_range for a track there is not and std::invalid_argument for
    // one that is not a Group.
    void set_folded(TrackId group, bool folded);
    [[nodiscard]] bool is_folded(TrackId group) const;
    // The positions of the tracks that are in no folded Group, in order.
    [[nodiscard]] std::vector<std::size_t> shown_tracks() const;
    // Those of the tracks that are in no other of them, in order.
    [[nodiscard]] std::vector<TrackId> outermost(const std::vector<TrackId>& tracks) const;
    // One past the position of the last track that the one at `position` holds,
    // to any depth: the next position if it is no Group, or an empty one.
    [[nodiscard]] std::size_t track_end(std::size_t position) const;

    // Track editing (GRID-6). Each throws std::out_of_range for a track that
    // does not exist.
    //
    // Deletes the track and its clips, what it holds if it is a Group
    // (GRP-2), and the Sends to it if it is a Return (SEND-2). The outputs that went
    // to an Audio Track it deleted go to Main or their Group again (or, where their
    // sound would come back from there, to their Sends only), and the inputs that took
    // a track it deleted take none.
    void remove_track(TrackId track);
    // Adds a copy after `track`, named "<name> copy", with copies of its
    // clips (new ids, sharing the audio); returns its id. A Group's copy holds
    // copies of what it holds (GRP-7), with the names they have. The copies send
    // what the originals do; nothing sends to a Return's copy yet (proposed).
    TrackId duplicate_track(TrackId track);

    // ---- Pasting (PRJ-42) -----------------------------------------------------
    //
    // Each puts copies of what `from` holds into this Project, with new ids, and
    // returns those. `from` is this Project as it is, or as it was when something was
    // copied. The Amounts that reach what is copied come along, as in every copy
    // (STK-31), and what names something that is gone by now, or would close a loop
    // now, names nothing. A copy whose name is taken where it goes is "<name> copy",
    // or for a Layer the next "Layer n". Each throws std::out_of_range for something
    // there is not and std::invalid_argument for what cannot go there; the Project is
    // then unchanged.

    // Tracks, a Group with all it holds. They go after `after`, into its Group if it is
    // in one; Returns among the Returns; without `after`, at the end.
    std::vector<TrackId> paste_tracks(const Project& from, const std::vector<TrackId>& tracks,
                                      std::optional<TrackId> after);
    // Devices of one chain, in its order, into the Layer's chain or the track's own: after
    // `after`, or at the end. An Instrument takes the place of the one there.
    std::vector<DeviceId> paste_devices(const Project& from, const std::vector<DeviceId>& devices,
                                        TrackId track, std::optional<LayerId> layer,
                                        std::optional<DeviceId> after);
    // A Layer into a Stack of the same kind, after `after` or at the end.
    LayerId paste_layer(const Project& from, LayerId layer, DeviceId stack,
                        std::optional<LayerId> after);
    // A Modulator, after the owner's others. What it moves is not copied: that would move
    // something else's controls.
    ModulatorId paste_modulator(const Project& from, ModulatorId modulator, ModulatorOwner owner);
    // Makes the settings of the device, of a Stack all that is in it, those of `source` in
    // `from`, which is of the same kind (preset_kind()): for a preset (DEV-3). It keeps its
    // id, and with it the mappings to it; whether it is on; what it listens to; and its
    // other state. Throws std::invalid_argument for one of another kind.
    void replace_settings(DeviceId device, const Project& from, DeviceId source);
    // The same for a Modulator, which keeps its name, its colour and the track that starts it
    // or that it follows.
    void replace_settings(ModulatorId modulator, const Project& from, ModulatorId source);
    // New ids here are none of those that `other` has.
    void skip_ids_of(const Project& other) noexcept;
    void rename_track(TrackId track, std::string name);
    void set_track_colour(TrackId track, std::optional<Colour> colour);
    // Moves the track to where the track at position `index` (clamped to the
    // last) is, shifting the others. A Group takes what it holds along. The
    // track stays in the Group it is in, at the end of it nearest to `index` if
    // that is elsewhere, and passes a Group beside it whole. Returns move among
    // the Returns alone, and other tracks before them.
    void move_track(TrackId track, std::size_t index);

    // ---- MIDI output and MIDI clips (TRK-12, MID-1..3, MID-10) ----------------
    //
    // These change the Project only; the engine plays them once handed the
    // Project with Engine::update(). Each throws std::out_of_range if there is
    // no such track, Scene or clip, IncompatibleSlot if the track is not a MIDI
    // Track or the clip is an audio clip, and std::invalid_argument if a
    // value is not valid (the clip is then unchanged).

    // Where a MIDI Track sends its notes (TRK-12); empty for nowhere. Throws
    // std::invalid_argument for an empty port name, a channel not from 1 to 16,
    // a port as well as a track, or a track that is no other MIDI Track (TRK-26),
    // and IncompatibleSlot for an Audio Track.
    void set_track_midi_output(TrackId track, std::optional<MidiOutputTarget> output);
    // What a MIDI Track listens to, and when (TRK-10, TRK-11, TRK-26). Throws
    // std::invalid_argument for an empty port name, a channel not from 1 to 16, a
    // track as well as a port or a channel, a track that is no other MIDI Track, and
    // one that would close a loop; and IncompatibleSlot for an Audio Track.
    void set_track_midi_input(TrackId track, MidiInputSource input);
    // The loop that `track` would close by taking the notes of `from` (TRK-27), as the
    // tracks whose notes would go round it, from `from` on; empty if none. Notes sent to
    // another track's Instrument are not among that track's own, so they close none.
    // Throws std::out_of_range for a track there is not.
    [[nodiscard]] std::vector<TrackId> loop_of_midi_input(TrackId track, TrackId from) const;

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
                                         const std::filesystem::path& file,
                                         MidiFileNotes notes = MidiFileNotes::plain);

    // Adds a note, keeping the clip's notes free of overlaps (MID-3, MID-25).
    void add_midi_note(ClipId id, const MidiNote& note);
    // Takes the marks of what was lost from the audio clip (REC-32).
    void dismiss_gaps(ClipId id);
    // Which transients of an audio clip count (AUD-53): from 0, none that was found, to 1.
    void set_transient_sensitivity(ClipId id, double sensitivity);
    // The user's own changes to them, by frames as transients_of() gives them. One is added
    // where there is none yet; one that is not there cannot be taken away or moved. They throw
    // std::invalid_argument for a frame outside the audio, and for a clip that is offline.
    void add_transient(ClipId id, std::size_t frame);
    void remove_transient(ClipId id, std::size_t frame);
    void move_transient(ClipId id, std::size_t from, std::size_t to);
    // Moves, resizes or copies several notes in one change (MID-23..25): see
    // place_notes(). Throws what it does, and for a clip that is not there as
    // add_midi_note() does; the clip is then unchanged.
    void place_midi_notes(ClipId id, std::span<const NotePlacement> placements, bool copy);
    // Gives the clip other notes, as the tools for several make them (note_tools.hpp). Throws
    // std::invalid_argument unless they satisfy valid_notes(), and for a clip that is not
    // there as add_midi_note() does; the clip is then unchanged.
    void set_midi_notes(ClipId id, std::vector<MidiNote> notes);
    // The scale that its notes are edited by, or none. Throws as set_scale() does.
    void set_midi_clip_scale(ClipId id, const std::optional<Scale>& scale);
    // The clip turned round in time, and `times` / `parts` as long (NOTE-5): notes, the curves
    // of controllers, and what plays and goes round (midi_clip_transforms.hpp).
    void reverse_midi_clip(ClipId id);
    void stretch_midi_clip(ClipId id, Tick times, Tick parts);
    // Removes the notes at `indices` in the clip's notes, all or none. Throws
    // std::out_of_range for an index past the last note and
    // std::invalid_argument for one given twice.
    void remove_midi_notes(ClipId id, std::span<const std::size_t> indices);
    // Removes the note at `index` in the clip's notes. Throws std::out_of_range
    // for an index past the last.
    void remove_midi_note(ClipId id, std::size_t index);

    // The clip's length in ticks, above 0, and at least as far as its region
    // reaches.
    void set_midi_clip_length(ClipId id, Tick length);
    // The part that plays (MID-10): `start` from 0, before `end`; `end` within
    // the clip's length, empty for the length.
    void set_midi_clip_region(ClipId id, Tick start, std::optional<Tick> end);
    // Loop on or off, with a loop start and length in ticks; empty is the
    // clip's region (MID-10). `length` must be positive.
    void set_midi_clip_loop(ClipId id, bool loop,
                            std::optional<Tick> loop_start = std::nullopt,
                            std::optional<Tick> loop_length = std::nullopt);

    // ---- Devices (TRK-1, TRK-2, TRK-3, CV-10, CV-20, CV-30) -------------------
    //
    // These change the Project only; the engine plays them once handed the
    // Project with Engine::update(). They are the same for every kind of Device.
    // Each throws std::out_of_range if there is no such track or Device, and
    // std::invalid_argument for a Device that cannot go there or a setting
    // outside its limits (check_settings()); the Project is then unchanged.
    //
    // `track` may be `main_track` in each, for the effects on Main (MIX-7);
    // only audio effects go there.

    // Puts `device` at the end of the track's chain, with a new id. One that
    // takes the Instrument position (takes_instrument_position()) goes there
    // instead, first in the chain, replacing the one there; only a MIDI Track
    // has that position (PLG-4). The Amounts that reached the one replaced go.
    DeviceId add_device(TrackId track, Device device);
    // Puts an instrument plugin in the MIDI Track's Instrument position, and an
    // audio effect at the end of the chain: std::invalid_argument for a plugin
    // that is not one (is_instrument(), is_audio_effect(), PLG-4).
    DeviceId set_instrument(TrackId track, const PluginInfo& plugin);
    DeviceId add_plugin_effect(TrackId track, const PluginInfo& plugin);

    // Removes the Device, and the Amounts that reach it (MOD-12).
    void remove_device(TrackId track, DeviceId device);

    // Freezes an Audio or a MIDI Track (FRZ-1) with what freeze_plan() had rendered. Its Devices
    // cannot be changed until it is unfrozen, which leaves the document as it was. Throws
    // std::invalid_argument for another track, and AudioFileError for a file that cannot be read.
    void freeze(TrackId track, const std::vector<RenderedPart>& parts);
    void unfreeze(TrackId track);
    // For Bounce (BNC-1). An Audio Track without clips or Devices right after this one, in the
    // same Group, whose strip and Sends are set as its are if `as_loud`, and else so that the
    // strip leaves a sound in the middle as loud as it is.
    TrackId add_track_for_bounce(TrackId of, std::string name, bool as_loud);
    // The track without the Devices that its bounced clips went through: all of them, or if they
    // were taken before the effects, all but those. A MIDI Track loses its clips and becomes an
    // Audio Track. It is not frozen any more.
    void leave_out_bounced(TrackId track, bool effects_too);
    // Of the frozen tracks, those with a clip whose rendered file is missing or cannot be read:
    // they are silent there until it is made again (FRZ-9).
    [[nodiscard]] std::vector<TrackId> tracks_to_freeze_again() const;
    [[nodiscard]] bool any_frozen() const noexcept;
    // The document as the engine plays it: a frozen track is an Audio Track without Devices or
    // an input, whose clips are the rendered ones, and nothing refers to what it lacks.
    [[nodiscard]] Project as_played() const;
    // Empties the track's Instrument position, whatever is there, if anything;
    // the Amounts that reach it go too.
    void remove_instrument(TrackId track);
    // Moves the Device to position `index` in the chain (TRK-2), the others
    // keeping their order. The Instrument position stays first: the Device in
    // it does not move, and no other moves before it. An index past the end is
    // the end.
    void move_device(TrackId track, DeviceId device, std::size_t index);
    // Moves it, a Stack with all it holds, to the chain of a track or of a Layer on it: after
    // `after`, or to the end; an Instrument takes the place of the one there. It keeps its id,
    // and with it all that is mapped to it or from it (TRK-40); what heard the notes or the
    // launches of the track it was on hears those of the new one, where that has them. Throws
    // std::out_of_range for what there is not and std::invalid_argument for a place it cannot
    // be in, itself included, changing nothing.
    void move_device_to(DeviceId device, TrackId track, std::optional<LayerId> layer,
                        std::optional<DeviceId> after);
    // What the user calls it (DEV-9): empty for what it is. A Stack always has a name.
    void rename_device(DeviceId device, std::string name);

    // Changes the settings of a Device of this kind: `change` is given a copy
    // to change, which then takes the Device's place in one step. Its id and
    // whether it takes the Instrument position stay as they are.
    template <typename Kind, typename Change>
    void change_device(TrackId track, DeviceId device, Change&& change)
    {
        const Kind* const kind = std::get_if<Kind>(&this->device(track, device));
        if (kind == nullptr) {
            throw std::out_of_range("Project: no such device");
        }
        Kind changed = *kind;
        std::forward<Change>(change)(changed);
        replace_device(track, device, std::move(changed));
    }
    // Changes one setting: set_device(track, clock, &ClockDevice::width_ms, 5.0).
    template <typename Kind, typename Setting>
    void set_device(TrackId track, DeviceId device, Setting Kind::* setting,
                    std::type_identity_t<Setting> value)
    {
        change_device<Kind>(track, device,
                            [&](Kind& changed) { changed.*setting = std::move(value); });
    }

    // Changes one setting of an effect that comes with Evenflow (FX-1), by its
    // place in the effect's table.
    void set_effect_setting(TrackId track, DeviceId device, std::size_t setting, double value);

    // ---- Stacks (STK-1, STK-3, STK-5, STK-10, STK-11) --------------------------
    //
    // A Stack is added, moved, switched off, changed and removed as any Device
    // is, and so is a Device in one of its Layers: the Device functions above find a
    // Device wherever it is in the track's chain, and move it within the chain that
    // holds it. Adding a Stack gives it, its Layers and all they hold new ids.
    //
    // A Layer's id names it in the whole Project. Each of these throws
    // std::out_of_range if there is no such Layer, and std::invalid_argument for a
    // Device that cannot go there or a setting outside its limits; the Project is
    // then unchanged.

    // The Layer with this id, wherever it is; null if there is none.
    [[nodiscard]] const Layer* layer(LayerId layer) const noexcept;
    // The Stack that holds it, and the track with that, or Main; null if none.
    [[nodiscard]] const StackDevice* stack_of(LayerId layer) const noexcept;
    [[nodiscard]] const Track* track_with(LayerId layer) const noexcept;
    // Puts `device` at the end of the Layer's chain, with a new id, or one that takes the
    // Instrument position there, as add_device() does: only in an Instrument Stack. On
    // Main, a Group or a Return audio effects only.
    DeviceId add_device_to_layer(LayerId layer, Device device);
    // Turns the Devices from `first` to `last`, which are in one chain in that order, into
    // a Stack with one Layer that holds them (STK-2), and returns its id: an Instrument
    // Stack if `first` is in the Instrument position. They keep their ids, and so all that
    // reaches them.
    DeviceId stack_devices(TrackId track, DeviceId first, DeviceId last);
    // Puts what is in the only Layer of the Stack in its place (STK-2). Throws
    // std::invalid_argument if it has none or several. The Amounts that reach the
    // Layer's strip go, and the Stack's Macros. Its Modulators go on in the Stack around
    // it, or else on the track.
    void unstack(TrackId track, DeviceId stack);
    // Puts a copy of the Effect Stack right after it, with " copy" after its name, copies of
    // all it holds and of the Amounts that reach any of that (STK-30, STK-31); returns
    // its id. Throws std::invalid_argument if it is not one: a chain has one Instrument.
    DeviceId duplicate_stack(DeviceId stack);
    // Adds an empty Layer at the end of the Stack, which passes its input through
    // (STK-5), named "Layer n" by the lowest n that none of the Stack's has; returns
    // its id.
    LayerId add_layer(TrackId track, DeviceId stack);
    // Removes the Layer, with all it holds, and the Amounts that reach any of it
    // (MOD-12).
    void remove_layer(LayerId layer);
    // Puts a copy of the Layer right after it, named as add_layer() names one and not
    // soloed, with copies of what it holds and of the Amounts that reach them, from
    // the same Sources, or from the copies of those that it holds; returns its id.
    LayerId duplicate_layer(LayerId layer);
    // Moves the Layer to position `index` among its Stack's, the others keeping their
    // order. An index past the end is the end.
    void move_layer(LayerId layer, std::size_t index);
    void rename_layer(LayerId layer, std::string name);
    void set_layer_colour(LayerId layer, std::optional<Colour> colour);
    // Its volume, pan, mute and solo, with a track's limits (STK-10).
    void set_layer_strip(LayerId layer, const MixerStrip& strip);
    // The keys and velocities it plays, in an Instrument Stack (STK-20). A note that sounds
    // plays on where it started (STK-23).
    void set_layer_zones(LayerId layer, const NoteZones& zones);
    // Where its Stack's Layer Selector has it play (STK-22).
    void set_layer_selector_zone(LayerId layer, const NoteZone& zone);
    // Gives each Layer of the Stack an equal part of the selector's range, in order and
    // without fades (STK-26). With more Layers than values, neighbours share one.
    void spread_selector_zones(TrackId track, DeviceId stack);

    // Macros (MAC-1), which are Modulation Sources: a Stack has up to Macro::max_count.
    // The Macro with this id, on any track or on Main, and that track; null if there is none.
    [[nodiscard]] const Macro* macro(MacroId macro) const noexcept;
    [[nodiscard]] const Track* track_with(MacroId macro) const noexcept;
    // Adds one after the Stack's others.
    MacroId add_macro(TrackId track, DeviceId stack);
    // Removes it with its mappings (MOD-12). Throws std::out_of_range if there is none.
    void remove_macro(MacroId macro);
    // Gives the Macro with that id this name, colour, value and default value.
    void set_macro(const Macro& macro);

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
    // What it sets as its clips start (GRID-45). Throws std::invalid_argument for a time
    // signature that is not valid.
    void set_scene_tempo(std::size_t scene, std::optional<Tempo> tempo);
    void set_scene_time_signature(std::size_t scene, std::optional<TimeSignature> signature);
    // Throws std::invalid_argument if it is not valid().
    void set_scene_next_action(std::size_t scene, const NextAction& action);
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
    // Puts what the track's own MIDI effects make of the clip's notes (MFX-4) into a clip in the
    // next empty Slot below it, or in a new Scene after the last without one; returns that
    // Scene's position. Throws std::invalid_argument if the Slot holds no MIDI clip or the track
    // has no such effect.
    std::size_t notes_to_clip(TrackId track, std::size_t scene);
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
    // Clips whose sound is played from the disk and could not be read any more are offline
    // from now on (DSK-7), and frozen tracks that played it have to be frozen again (FRZ-9).
    // Whether there were any.
    bool let_go_of_unreadable();

    // Opens sound files as those of its clips are: from the disk if they are long (DSK-1). May
    // be called on any thread, also after the Project is gone.
    [[nodiscard]] SoundOpener sound_opener();
    // Files longer than this many seconds are played from the disk, if they are opened from
    // now on.
    void set_from_disk_if_longer_than(double seconds)
    {
        services_.from_disk.longer_than = seconds;
    }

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

    // Adds a sine LFO to the Project itself, to the track, Main included, or to the
    // Stack, after its others. It is synced, a cycle a bar (LFO-3), and named "LFO 1", "LFO 2",
    // ... ("Project LFO 1", ... for the Project's own) by the first number its
    // owner has not given another (MOD-17).
    ModulatorId add_lfo(ModulatorOwner owner = {});
    // Adds an envelope (ENV-1) as add_lfo() adds an LFO, named "ENV 1", ...
    // The notes of a MIDI Track start it, a copy for each voice; the launches on an Audio
    // Track; and the transport elsewhere (TOOL-47). On a Stack, as on its track.
    ModulatorId add_envelope(ModulatorOwner owner = {});
    // Adds a follower (FOL-1) as add_lfo() adds an LFO, named "FOL 1", ... It
    // listens to its own track, or Main, before the effects.
    ModulatorId add_follower(ModulatorOwner owner = {});
    // Adds a step sequencer (SEQ-1) as add_lfo() adds an LFO, named "SEQ 1",
    // ... It is synced, a 1/16 note a step (SEQ-2), and the transport
    // starts it.
    ModulatorId add_step_sequencer(ModulatorOwner owner = {});
    // Adds a random Modulator (RND-1) as add_lfo() adds an LFO, named "RND 1", ...
    // It drifts, synced, a 1/2 note a step (RND-2), and the transport starts it.
    ModulatorId add_random(ModulatorOwner owner = {});
    // With one channel at 100 % (TOOL-9).
    ModulatorId add_attenuverter(ModulatorOwner owner = {});
    // One of any kind, with these settings, as those above add theirs. On a MIDI Track, one that
    // notes start has a copy for each voice (VOX-1); Clip Modulation only goes on an Audio or
    // MIDI Track (CLM-1).
    ModulatorId add_module(ModulatorKind kind, ModulatorOwner owner = {});
    // Notes to CV (TOOL-54), which on a MIDI Track takes its notes from the start.
    ModulatorId add_notes_to_cv(ModulatorOwner owner = {});
    // The Project's own Modulators, in their order; a track's are in
    // Track::modulators, and a Stack's in StackDevice::modulators.
    [[nodiscard]] const std::vector<Modulator>& modulators() const noexcept
    {
        return contents_.modulators;
    }
    // Removes the Modulator and its Amounts (MOD-12), those to its settings too.
    void remove_modulator(ModulatorId modulator);
    // Gives the Modulator with the id of `modulator` its name, colour, switch,
    // settings, if all are within their limits (check_settings()). It stays where it is.
    void set_modulator(const Modulator& modulator);
    // What is patched to the gate that starts it (TOOL-47), nothing for one that has none.
    [[nodiscard]] std::vector<ModulationSource> gates_into(ModulatorId modulator) const;
    // Whether it is such a gate.
    [[nodiscard]] bool is_gate(const ModulationDestination& destination) const noexcept;
    // Patches this one there in place of all that is, or nothing: then only a hand starts it.
    // Does nothing to one without such a gate.
    void set_gate(ModulatorId modulator, const std::optional<ModulationSource>& source);
    // One that the transport or nothing starts is started by its track's notes from then on.
    void set_per_voice(ModulatorId modulator, bool per_voice);
    // Gives the LFO these settings.
    void set_lfo(ModulatorId lfo, const Lfo& settings);
    // Lets the LFO run freely, at this rate.
    void set_lfo_rate(ModulatorId lfo, double rate_hz);
    // A copy of the Modulator after it, named as it is with " copy" (MOD-18).
    // `with_amounts` copies its Amounts as well: those from it, but for a Range
    // mapping, which its Destination can have only one of (MOD-5); those to its
    // settings; and those that move the strengths of these.
    ModulatorId duplicate_modulator(ModulatorId modulator, bool with_amounts);
    // Moves the Modulator to the end of another owner's. It keeps its id, so its
    // Amounts go with it (MOD-18).
    void move_modulator(ModulatorId modulator, ModulatorOwner owner);
    // Puts the Modulators of an owner in rows (TOOL-68), from the top and from the left, which is
    // the order that it then has them in. `rows` has each of them once, in max_rows at most.
    void arrange_modulators(ModulatorOwner owner, std::span<const std::vector<ModulatorId>> rows);
    // What it belongs to; for a Stack's, with the track that is on.
    [[nodiscard]] ModulatorOwner modulator_owner(ModulatorId modulator) const;
    // The tag of a Modulator, a Macro or what a note has of its own (MOD-23), such as "L1",
    // "M3" or "N1"; of what a voice puts out, "V" and the voice's number. Empty for one that
    // is not there.
    [[nodiscard]] std::string tag_of(const ModulationSource& source) const;
    // The track that holds the Modulator, perhaps Main and perhaps in a Stack; nothing
    // if it is the Project's own.
    [[nodiscard]] std::optional<TrackId> modulator_track(ModulatorId modulator) const;
    [[nodiscard]] const Modulator& modulator(ModulatorId modulator) const;
    // The same, or null if there is none.
    [[nodiscard]] const Modulator* find_modulator(ModulatorId modulator) const noexcept;
    // Whether a Modulator can have a copy for each voice (VOX-1, TOOL-73): on a MIDI Track or a
    // Stack inside one, and not one that there is only one of, such as a follower.
    [[nodiscard]] bool can_be_per_voice(ModulatorId modulator) const noexcept;
    // What of that it hears stands in the way, if anything: a module with one value for all, or
    // the notes of a cable. The LFO, the envelope, the step sequencer and the random Modulator
    // hear anything.
    [[nodiscard]] std::optional<std::string> per_voice_refusal(ModulatorId modulator) const;
    // Whether it has the copies now. One that was set to goes back to them once nothing that is
    // patched to it stands in the way.
    [[nodiscard]] bool per_voice(ModulatorId modulator) const noexcept;
    // Its LFO; throws std::out_of_range if it is another kind.
    [[nodiscard]] const Lfo& lfo(ModulatorId lfo) const;

    // Whether the Destination is in the Project, so that an Amount can reach it.
    [[nodiscard]] bool has(const ModulationDestination& destination) const noexcept;
    // What is known of the setting an effect has there; null if there is none.
    [[nodiscard]] const EffectSetting*
    effect_setting(const EffectSettingDestination& set) const noexcept;
    // The same for a Source: a Modulator, a Macro, a voice of a pitch and gate device, or
    // what the notes of a MIDI Track have.
    [[nodiscard]] bool has(const ModulationSource& source) const noexcept;

    // Every Amount, in the order they were made (MOD-9: no limit).
    [[nodiscard]] const std::vector<ModulationAmount>& amounts() const noexcept { return contents_.amounts; }
    // Maps the Source to `destination`, on any track (MOD-11) or another Amount
    // (MOD-7), with an Offset of `strength` (MOD-2, MOD-10).
    // Whether what it puts out only ever goes one way from 0, as a voice's gate does and what
    // has a range from 0 V up (TOOL-43).
    [[nodiscard]] bool goes_one_way(const ModulationSource& source) const noexcept;
    // Sets the range of one of a module's outputs (TOOL-43).
    void set_output_range(const ModuleOutput& output, OutputRange range);
    AmountId add_offset(const ModulationSource& source, const ModulationDestination& destination,
                        double strength);
    // Makes the Amount an Offset of this strength, from -1 to +1 (MOD-2).
    void set_amount_strength(AmountId amount, double strength);
    // Makes the Amount a Range mapping between these, in the Destination's own
    // units (MOD-3, see ModulationAmount::minimum). A volume above +6 dB is
    // taken as +6 dB, and a Send's level above 0 dB as 0 dB. Throws
    // std::invalid_argument also if another Amount is the Destination's Range
    // mapping already: it has at most one (MOD-5).
    void set_amount_range(AmountId amount, double minimum, double maximum);
    // Lets the Amount move its Destination by one octave for each volt (TOOL-45). Throws
    // std::invalid_argument if that is neither a pitch nor a frequency.
    void set_amount_octaves(AmountId amount);
    // Takes the Amount to another Destination, with its strength, curve and polarity; a
    // Range mapping then goes between `minimum` and `maximum`, in the new one's units. It
    // keeps its id and its place. Throws as add_offset() and set_amount_range() do.
    void move_amount(AmountId amount, const ModulationDestination& destination, double minimum,
                     double maximum);
    // How the Amount bends its Source's output, from -1 to +1 (MOD-4), and
    // whether it takes it as unipolar (MOD-16). Both stay when the mode changes.
    void set_amount_curve(AmountId amount, double curve);
    void set_amount_unipolar(AmountId amount, bool unipolar);
    // What reaches the Destination; nothing if it is not in the Project.
    [[nodiscard]] DestinationAmounts amounts_to(
        const ModulationDestination& destination) const noexcept;
    // Removes the Amount and those that move its strength (MOD-12).
    void remove_amount(AmountId amount);

    // The controls that move parameters (MAP-1), in the order they were mapped. One control
    // may have several (MAP-3).
    [[nodiscard]] const std::vector<ControllerMapping>& controller_mappings() const noexcept
    {
        return contents_.controller_mappings;
    }
    // Adds it, with an id of its own in place of the one given. The port need not be there
    // (MAP-4). Throws std::out_of_range if the Destination is not in the Project, and
    // std::invalid_argument for a port without a name, a number beyond 127, one that the kind
    // has no use for, a channel beyond 1 to 16, or an end that the Destination cannot have.
    // It goes with its Destination, and a duplicated track has none (MAP-11).
    ControllerMappingId add_controller_mapping(ControllerMapping mapping);
    // Puts it in place of the one with its id, under the same rules.
    void set_controller_mapping(const ControllerMapping& mapping);
    void remove_controller_mapping(ControllerMappingId mapping);

    // The pads that launch Slots and Scenes (GRID-80), in the order they were mapped.
    [[nodiscard]] const std::vector<PadMapping>& pad_mappings() const noexcept
    {
        return contents_.pad_mappings;
    }
    // Adds it, with an id of its own. Throws std::out_of_range if its track or Scene is not in
    // the Project, or the track is a Return, and std::invalid_argument for what refusal() says. A block may go beyond the
    // last track or Scene, where its pads do nothing. When the first track or Scene goes, the
    // block starts with the next, and one that has none left goes (MAP-11).
    PadMappingId add_pad_mapping(PadMapping mapping);
    void set_pad_mapping(const PadMapping& mapping);
    void remove_pad_mapping(PadMappingId mapping);

    // The buttons that switch tracks and Devices (MAP-15), in the order they were mapped.
    [[nodiscard]] const std::vector<SwitchMapping>& switch_mappings() const noexcept
    {
        return contents_.switch_mappings;
    }
    // Whether it is in the Project and can be switched so: only an Audio or a MIDI Track is
    // armed, a Return has nothing to stop, and Main none of these.
    [[nodiscard]] bool has(const SwitchTarget& target) const noexcept;
    // Adds it, with an id of its own. Throws std::out_of_range where has() is false, and
    // std::invalid_argument for what refusal() says. It goes with its target (MAP-11).
    SwitchMappingId add_switch_mapping(SwitchMapping mapping);
    void set_switch_mapping(const SwitchMapping& mapping);
    void remove_switch_mapping(SwitchMappingId mapping);

    // Whether it is in the Project and takes notes (TOOL-51): a MIDI Track, a Layer on one, or
    // a module that says so.
    [[nodiscard]] bool takes_notes(const NotesInput& input) const noexcept;
    // Whether CV is patched to it by three jacks (TOOL-51).
    [[nodiscard]] bool has_notes_jacks(const NotesInput& input) const noexcept;
    [[nodiscard]] bool sends_notes(const NotesSource& source) const noexcept;
    // Every cable that carries notes (TOOL-49), in the order they were made. Each goes with
    // either end, and is copied with what it goes to.
    [[nodiscard]] const std::vector<NotesCable>& notes_cables() const noexcept
    {
        return contents_.notes_cables;
    }
    // From a MIDI Track to a Layer or a module. Throws std::invalid_argument, saying why, if
    // those cannot be joined: between two tracks it is set_track_midi_input() that does so.
    NotesCableId add_notes_cable(const NotesSource& from, const NotesInput& to);
    // Why not, or nothing where they can be.
    [[nodiscard]] std::optional<std::string> notes_cable_refusal(const NotesSource& from,
                                                                 const NotesInput& to) const;
    void remove_notes_cable(NotesCableId cable);

    // ---- Automation (AUT-1) -------------------------------------------------

    // Every Lane, in the order they were made. A Lane goes with its Destination: it is copied
    // with it, and removed with it (AUT-20).
    [[nodiscard]] const std::vector<AutomationLane>& lanes() const noexcept { return contents_.lanes; }
    // The Destination's; null if it has none.
    [[nodiscard]] const AutomationLane*
    lane(const ModulationDestination& destination) const noexcept;
    // Gives the Destination these points in place of what it had; none takes its Lane away. A
    // volume above +6 dB is taken as +6 dB, and a Send's level above 0 dB as 0 dB. Throws
    // std::out_of_range if the Destination is not there, and std::invalid_argument if
    // points_refusal() has something to say.
    void set_automation(const ModulationDestination& destination, AutomationPoints points);
    // Takes away every Lane.
    void clear_automation() noexcept { contents_.lanes.clear(); }
    // Gives the clip, which is in a Slot, these points for a Destination on its own Track
    // (CLA-1) in place of what it had; none takes them away. With a `length`, above 0, they go
    // round by themselves. Refuses what set_automation() does.
    void set_clip_automation(ClipId clip, const ModulationDestination& destination,
                             AutomationPoints points,
                             std::optional<Tick> length = std::nullopt);
    [[nodiscard]] const std::vector<ClipAutomation>& clip_automation(ClipId clip) const;
    // Gives the clip, in a Slot or on the Timeline, these points for a Clip Modulation Source of
    // its own Track (CLM-1) in place of what it had; none takes them away. Their values are from
    // -1 to 1. The `length` is as in set_clip_automation().
    void set_clip_curve(ClipId clip, ModulatorId source, AutomationPoints points,
                        std::optional<Tick> length = std::nullopt);
    [[nodiscard]] const std::vector<ClipCurve>& clip_curves(ClipId clip) const;
    // The curve of a controller in a MIDI clip (MID-43), a take too; no points take it away.
    // Throws std::invalid_argument for points that points_refusal() refuses.
    void set_controller_curve(ClipId clip, const MidiController& controller,
                              AutomationPoints points);
    // The Track's Sources of that kind, in their order.
    [[nodiscard]] std::vector<ModulatorId> clip_modulation(TrackId track) const;
    // Whether one can still be added there: to an Audio or MIDI Track with fewer than
    // ClipModulation::most.
    [[nodiscard]] bool can_add_clip_modulation(TrackId track) const noexcept;
    ModulatorId add_clip_modulation(TrackId track);
    // Whether any clip has Clip Automation for the Destination.
    [[nodiscard]] bool has_clip_automation(const ModulationDestination& destination) const noexcept;

    // ---- Controls in Perform (PRJ-43) ---------------------------------------

    static constexpr std::size_t max_perform_controls = 16;

    // Puts the control of `destination` last among those of its own track, or, where it is on
    // none, as a Modulator of the Project's, of `track`. Does nothing if it is there already.
    // Throws std::out_of_range if either is not there, and std::invalid_argument if the track
    // has as many as it can, or for the pitch of a voice, which has no control.
    void show_in_perform(TrackId track, const ModulationDestination& destination);
    // Takes it out of the track it is in, if it is in any.
    void hide_in_perform(const ModulationDestination& destination);
    [[nodiscard]] bool shown_in_perform(const ModulationDestination& destination) const noexcept;
    // The track that the Destination is on, perhaps Main: that of what is mapped, for a
    // strength. None for what is the Project's, or not there.
    [[nodiscard]] std::optional<TrackId>
    track_of(const ModulationDestination& destination) const noexcept;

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
    // Where the track is in tracks(); throws std::out_of_range if it is not.
    [[nodiscard]] std::size_t position_of(TrackId track) const;
    // Gives every track one Send for each Return, in their order (SEND-2): those it
    // has, and new ones. For after any change of which Returns there are and where.
    void arrange_sends();
    // The way that the sound of `from` takes to `to` by outputs and inputs (TRK-20,
    // TRK-23), as the tracks on it from `from` on, but for `to`; empty if there is
    // none. Each of `moved` counts as in the Group `into`, or in none.
    [[nodiscard]] std::vector<TrackId> way_between(TrackId from, TrackId to,
                                                   const std::vector<TrackId>& moved = {},
                                                   std::optional<TrackId> into = {}) const;
    // Whether the sound of some track comes back to it.
    [[nodiscard]] bool has_loop() const;
    // Makes the document whole again, by all the rules below. Every edit that adds, takes away
    // or moves a track, a Device, a Layer, a Macro, a Modulator or an Amount ends with it, so
    // that none has to know which of them it needs. Crossfades are not in it: they go with
    // the edits of a Timeline, and stay when only the tempo moves their clips apart.
    void make_whole();
    // Forgets the outputs and inputs that lead to tracks there are no longer.
    void drop_loose_routes();
    [[nodiscard]] bool is_plugin_on(TrackId track, DeviceId device) const;
    // Moves the tracks from position `from` up to `end` to before the one at
    // `to`, which is none of them; returns the first one's new position.
    std::size_t move_tracks(std::size_t from, std::size_t end, std::size_t to);
    // The Devices of a track, or of Main; throws if there is no such track.
    std::vector<Device>& devices_on(TrackId track);
    [[nodiscard]] const std::vector<Device>& devices_on(TrackId track) const;
    [[nodiscard]] const Device& device(TrackId track, DeviceId device) const;
    void replace_device(TrackId track, DeviceId device, Device changed);
    // The chain of the track, or of a Layer in it, that holds the Device; throws
    // std::out_of_range if none does.
    std::vector<Device>& chain_of(TrackId track, DeviceId device);
    // Throws std::out_of_range if there is no such Layer.
    Track& track_holding(LayerId layer);
    Layer& layer_in(LayerId layer);
    // Checks that `device` may go in the track's chain, or in a Layer there.
    void check_place(TrackId track, const Device& device) const;
    // Puts it at the end of the chain, or first in it if it takes the Instrument position,
    // in place of what is there.
    void put_in(std::vector<Device>& chain, Device device);
    // The ids that what is in a copy had, each with its new one.
    struct RenewedIds {
        std::vector<std::pair<TrackId, TrackId>> tracks;
        std::vector<std::pair<DeviceId, DeviceId>> devices;
        std::vector<std::pair<LayerId, LayerId>> layers;
        std::vector<std::pair<MacroId, MacroId>> macros;
        std::vector<std::pair<ModulatorId, ModulatorId>> modulators;
        // A track that something was copied from, and the one the copy is on, whose notes
        // it hears instead (VOX-2).
        std::vector<std::pair<TrackId, TrackId>> notes;
        // The same of its launches (TOOL-47).
        std::vector<std::pair<TrackId, TrackId>> launches;
    };
    // The copies are on `to`, if that has notes or launches; `from` is of the Project copied from.
    void hear_notes_of(TrackId to, TrackId from, RenewedIds& renewed) const;
    // What has gone with its ids to another track: what it heard of `from` it hears of `to`, and
    // who took its further outputs still does.
    void follow_to_track(RenewedIds& moved, TrackId from, TrackId to);
    // Gives the Device, and all that a Stack holds, new ids, which are added to `renewed`.
    void renew_ids(Device& device, RenewedIds& renewed);
    void renew_ids(std::vector<Modulator>& modulators, RenewedIds& renewed);
    // Copies the Amounts that reach what was copied, to the copies: from the copy of their
    // Source where that was copied too, and otherwise from the same Source. What the
    // originals' Sources do to anything else is not copied, so that a copy never moves
    // something else's controls (STK-31, MOD-11).
    // `from` is the Project that the originals are in. Their Lanes are copied too (AUT-20).
    // What the `copies` show in Perform goes to their own controls.
    void copy_amounts(const RenewedIds& renewed, const Project& from,
                      std::span<Track> copies = {});
    // For it and for duplicate_modulator(): those that go to what was copied. `notes` says
    // which track's notes are heard in place of another's.
    void copy_notes_cables(const std::vector<NotesCable>& originals,
                           const DestinationCopies& copies,
                           std::span<const std::pair<TrackId, TrackId>> notes);
    // Throws as add_notes_cable() does.
    void check_notes_cable(const NotesSource& from, const NotesInput& to) const;
    // Moves what is patched to a module with the pieces of it, before it is changed to `now`.
    // Whether there are pieces that move: loose amounts are then dropped once it is changed.
    bool move_with(const Modulator& was, const ModulatorKind& now);
    // Whether the notes that go in there get to `to`, by any number of cables.
    [[nodiscard]] bool notes_lead(const NotesInput& from, const NotesSource& to) const;
    // A new module that takes notes hears those of the MIDI Track it is on.
    void hear_usual_notes(ModulatorId modulator);
    [[nodiscard]] bool hears_notes(ModulatorId modulator) const noexcept;
    // After that: a copy whose gate could not come along gets the usual one, and so with notes.
    void settle_gates(const RenewedIds& renewed, const Project& from);
    // What starts a new Modulator where this one is.
    [[nodiscard]] ModulationSource usual_gate(ModulatorId modulator) const;
    // The clip in the Slot has come from another Track: its Clip Automation is of the same
    // settings here, without that of what this Track does not have (CLA-6).
    void settle_clip_automation(Slot& slot, TrackId track);
    // Leaves out of all clips the Clip Automation and the curves of what is not in the document
    // any more, or no longer on their Track.
    void drop_loose_clip_automation();
    // Clip Modulation stays on an Audio or MIDI Track with room for it: throws otherwise.
    void require_room(const ModulatorKind& kind, const ModulatorOwner& owner) const;
    // The curves are of the Track's own Sources, as those of a clip that has come to it: in
    // their order, with those that are missing added (CLM-4).
    void settle_clip_curves(std::vector<ClipCurve>& curves, TrackId track);
    // Copies the Lanes that `copy_of` gives another Destination, which has none yet.
    void copy_lanes(const std::vector<AutomationLane>& originals,
                    const std::function<std::optional<ModulationDestination>(
                        const ModulationDestination&)>& copy_of);
    Modulator& modulator_in(ModulatorId modulator);
    [[nodiscard]] std::optional<ModulationDestination> gate_of(ModulatorId modulator) const;
    // Throws std::out_of_range if the owner is not there.
    std::vector<Modulator>& modulators_of(const ModulatorOwner& owner);
    // Puts it at the end of the owner's, with a new id, a tag and the name that goes with it.
    ModulatorId add_modulator(const ModulatorOwner& owner, Modulator modulator);
    // Gives each Modulator and Macro without a tag, or with one that another before it has,
    // the lowest number that its kind has free, and with that a name if it has none (MOD-23).
    void give_tags();
    // Takes away the Amounts whose Source or Destination has gone (MOD-12), and
    // then those that moved these; and the Lanes whose Destination has gone.
    [[nodiscard]] ControllerMapping checked(ControllerMapping mapping) const;
    void check(const PadMapping& mapping) const;
    void check(const SwitchMapping& mapping) const;
    // Before the tracks from `from` up to `end`, or the Scene, go: see add_pad_mapping().
    void leave_tracks(std::size_t from, std::size_t end);
    void leave_scene(std::size_t scene);
    void drop_loose_amounts();
    // The same for what is shown in Perform; what has moved to another track goes there.
    void settle_perform_controls();
    template <class Visit>
    void for_each_chain_owner(Visit&& visit)
    {
        visit(contents_.main);
        for (Track& track : tracks_) {
            visit(track);
        }
    }
    ModulationAmount& amount(AmountId amount);
    AudioClip copy_of(const AudioClip& clip);
    MidiClip copy_of(const MidiClip& clip);
    TimelineClip copy_of(const TimelineClip& placed);
    void put_on_timeline(Track& track, TimelineClip clip);
    [[nodiscard]] TimelineClip* take_in(ClipId id) noexcept;
    // Between a clip of the track's Timeline and the one after it, as *Use* does.
    void crossfade_after(Track& track, std::size_t n);
    // Crossfades go once their clips no longer touch (TED-14).
    void drop_loose_crossfades(Track& track);
    // Where a clip of the Timeline ends, before an edit of what it plays; and after it: one
    // that is longer now is held to the next clip (TLN-5), and its fades to it.
    [[nodiscard]] Tick placed_end(ClipId id);
    void settle(ClipId id, Tick end_before);
    // The clip and where it is on its track's Timeline: throws unless it is of audio there.
    std::pair<std::vector<TimelineClip>*, std::size_t> audio_on_timeline(ClipId clip);
    AudioClip read_audio(const std::filesystem::path& file, bool fit_to_tempo,
                         MediaStorage storage);
    std::vector<MidiClip> read_notes(const std::filesystem::path& file,
                                     MidiFileNotes notes);
    MidiClip& midi_clip_in(ClipId id);
    ClipBasics& sound_of_clip(ClipId id);
    // For what does not change how the clip sounds.
    MidiClip& notes_clip_in(ClipId id);
    AudioClip& audio_clip_in(ClipId id);
    // Stretches `clip` as an import does (AUD-20): from the tempo its file
    // states, if `metadata` has one, otherwise to the Project's tempo.
    // `transients` are those of the first `heard` frames of its file.
    void fit(AudioClip& clip, const FileTempo& metadata, std::span<const Transient> transients,
             std::size_t heard) const;
    static void take(AudioClip& clip, FittedAnchors fitted);
    // The place of a clip; throws std::out_of_range if there is no such clip.
    [[nodiscard]] ClipPlace where_is(ClipId id) const;
    // The clip on the Timeline, or null if it is in a Slot; throws as where_is() does.
    TimelineClip* placed(ClipId id);
    // After a change of what the clip plays: on the Timeline its end is written down.
    void pin_end(ClipId id);
    // Before a change of a clip's loop to `loop`: on the Timeline it stays as long as it is.
    void keep_length(ClipId id, bool loop);
    AudioClip& clip_in(ClipId id);
    // Changes the clip, whichever kind it is, by a call of `change` with it. Throws as
    // where_is() does.
    template <typename Change>
    void change_clip(ClipId id, Change change);
    const AudioClip* loaded(const std::filesystem::path& file) const;
    // Gives a clip read from a document the audio of its file (relative to
    // the folder, or absolute), as an import does: shared with a clip that
    // already holds it, or read through the cache with its overview started.
    // Throws as the cache does if it cannot be read.
    // After its folder or files changed: what is played from the disk is read from there.
    void read_from_own_files();
    [[nodiscard]] DecodeCache& cache();
    void load_media(AudioClip& clip);
    void load_frozen();
    // What is found out about a file in the background.
    struct Analysis {
        std::shared_ptr<const WaveformOverview> overview;
        std::shared_ptr<const FoundTransients> transients;
    };
    // `transients`: if they were found already.
    Analysis start_analysis(const std::filesystem::path& stored,
                            const std::shared_ptr<const AudioData>& audio,
                            std::optional<std::vector<Transient>> transients = std::nullopt);

    std::filesystem::path folder_;
    ProjectContents contents_;
    std::vector<Track> tracks_; // the rest of them
    // A new id, never made before while the Project has been open.
    std::uint64_t new_id() noexcept;

    // What is saved, and is no edit that an undo takes back:
    // the Groups that are folded, in no order. One that is gone may be among
    // them, for when an undo brings it back.
    std::vector<TrackId> folded_;
    bool loops_ = false;
    RecordSettings record_settings_;
    ScopeGroups scope_;

    // The next id never made while the Project has been open, which an undo
    // does not put back: new_id() makes the larger of the two.
    std::uint64_t unmade_id_ = 1;
    MediaServices services_;
};

} // namespace evenflow::engine
