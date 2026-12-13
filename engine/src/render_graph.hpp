// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The render graph: what the audio thread plays, compiled from the Project on
// the UI thread and handed over whole (ADR 0007, RT-2). Its structure (the
// tracks and their clips) never changes once compiled; the audio thread keeps
// what each part of it is doing in it too.
//
// So a node (a track, a device, a CV output) holds up to three things:
//  - what was compiled, fixed from then on;
//  - `playing`: what it is doing, which goes on across an edit (RT-2). When a
//    newer graph replaces this one, the whole of it moves to the node with the
//    same id there (take_over_from()). State that a click, a hanging note or a
//    jump would give away belongs in it, and then needs no more code;
//  - scratch for the block being rendered (a track's `block`), which means
//    nothing once the block is done.
//
// Launch quantization is resolved when compiling: each clip carries the
// distance between its launch boundaries in ticks, and the graph the one for
// stopping a track, so the audio thread only counts ticks.
//
// The mixer's settings (MIX-1..4, MIX-7) are not part of that structure: each
// track node and the graph hold them as atomics, which the UI thread writes
// (RenderGraph::set_mixer()) and the audio thread reads once per block, so a
// fader move needs no new graph. The audio thread smooths what it reads with
// GainRamps, which go on across an edit, as do the level meters (MIX-5).
//
// The modulation, and the value that each Destination has because of it, is
// worked out by DestinationValues before anything else of a block
// (run_modulation()). What has a Destination in it, such as a track's volume,
// gives its Base Value there and reads the value back. A plugin's parameters go
// to the plugin with its block (PluginParameters).
//
// A MIDI Track's pitch and gate device (CV-10) runs on the audio thread, in
// the graph, not in a Sandbox: the MIDI player puts its notes into the device's
// voices on their frames. run_modulation() renders the voices, as they are
// Modulation Sources (CV-17), and render_cv() writes their voltages, with what
// modulation adds to their pitch, to the CV outputs, through the same lines as the
// CV level devices. A clock
// output device (CV-30) adds its pulses to the same lines, from the transport's
// ticks.
//
// Plugins run in Sandboxes (PLG-10, PLG-11): an Audio Track's effects, and a
// MIDI Track's Instrument and the effects after it. Each block, every track
// with a chain of plugins hands it its audio, or its Instrument its notes
// (PLG-24), first (prepare_plugins()); the engine then runs the chains in
// rounds (send_plugins()). A chain is cut into runs of consecutive plugins in
// one Sandbox, fixed when the graph is compiled; round n hands the n-th run of
// every chain to its Sandbox, every Sandbox with work in the round is submitted
// before any is waited for, and the next round starts from what the last gave.
// A chain in one Sandbox is one run, so one round trip, whatever the other
// chains do; a chain across k runs costs k rounds, in the block, with no added
// latency. The mix then takes those tracks' sound from the Sandboxes' output.
//
// Every track's sound arrives as late as that of the chain with the most latency
// (LAT-1), fixed when the graph is compiled: a chain's plugins are late by what
// they report, and a delay line between the chain and the strip makes up the
// rest. A skipped plugin counts as reporting its latency though it adds none
// (TRK-3), so switching it moves nothing. The metronome is as late as the tracks.
// The strip's gains and the meter come after the delay, so they answer at once.
//
// The tracks render in parallel on the engine's WorkerPool (RT-3), one task
// per track: each renders its clips, its strip's gains and its meter into
// buffers of its own, touching nothing another track uses. The audio thread
// then adds the tracks into Main in track order, so the mix is the same sample
// for sample however many threads rendered it (SIG-4). Everything that touches
// the Sandbox, the MIDI ports or the graph as a whole stays on the audio thread.

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/delay_line.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/level_meter.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/midi_input_port.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/published.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/transport.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include "instrument_notes.hpp"
#include "pitch_gate_voices.hpp"
#include "stretch_engine.hpp"
#include "track_notes.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

// How a stretched clip plays (AUD-10, AUD-30): where each moment of the clip
// falls in the audio, and the part of the clip that plays, in ticks.
// Immutable once compiled; the graph's ClipNode owns it, and the voices
// playing it point to it.
struct StretchPlan {
    // High quality: the track's stretchers, which its voices play through.
    // Null for Repitch.
    std::shared_ptr<StretcherPool> stretchers;
    AnchorMap map;
    double start_tick = 0.0;
    double end_tick = 0.0; // without a loop, where the clip stops
    bool loop = false;
    double loop_start_tick = 0.0;
    double loop_end_tick = 0.0; // after loop_start_tick
    // High quality: the factor the pitch is moved by (AUD-43), exactly 1
    // where there is no transposition. The stretchers are made for it.
    double pitch_scale = 1.0;

    // Whether a clip in the middle of playing plays the same audio at the same
    // ticks under either plan (but for an end marker it has yet to reach).
    [[nodiscard]] bool plays_as(const StretchPlan& other) const noexcept EVENFLOW_REALTIME
    {
        return map == other.map && loop == other.loop
               && (!loop
                   || (loop_start_tick == other.loop_start_tick
                       && loop_end_tick == other.loop_end_tick));
    }
};

// How a clip plays (AUD-40..46), in frames of the audio it plays.
struct ClipSettings {
    std::size_t start = 0; // the first frame that plays
    std::size_t end = 0;   // the frame after the last one that plays
    double gain = 1.0;     // linear
    bool declick = true;
    // Not null: the clip is stretched and plays by this plan; `start`, `end`
    // and `declick` then do not apply.
    const StretchPlan* stretch = nullptr;
    friend bool operator==(const ClipSettings&, const ClipSettings&) noexcept = default;
};

// A clip a track can play.
struct ClipNode {
    ClipId id{};
    // Keeps the samples alive for as long as any graph holding them does.
    std::shared_ptr<const AudioData> audio;
    ClipSettings settings;
    // What settings.stretch points to, if the clip is stretched.
    std::shared_ptr<const StretchPlan> plan;
    // An inactive clip does not play when launched (AUD-46).
    bool active = true;
    // Ticks between the boundaries a launch waits for: the clip's own launch
    // quantization or else the Project's (TR-11); 0 for at once.
    Tick launch_step = 0;
};

// One clip sounding on a track.
struct Voice {
    const AudioData* audio = nullptr; // nullptr: silent
    ClipId clip{};
    std::size_t position = 0;    // the next frame of `audio` to play
    std::size_t fade_length = 0; // 0: not fading out
    std::size_t fade_left = 0;   // while fading: frames until silent
    // The part of the audio that plays, and the declick fades at its edges
    // (AUD-40, AUD-44): in frames, 0 where the edge is the file's own.
    std::size_t start = 0;
    std::size_t end = 0;
    std::size_t fade_in = 0;
    std::size_t fade_out = 0;
    // The clip's gain, moving to gain_target over gain_left frames so that a
    // change never steps (AUD-48).
    double gain = 1.0;
    double gain_target = 1.0;
    double gain_step = 0.0;
    std::size_t gain_left = 0;
    // A stretched voice (not null): where it is in the clip, in ticks, and the
    // segment of the Anchors it was last in. `position` then follows the audio
    // frame it plays.
    const StretchPlan* plan = nullptr;
    // The voice is at tick + elapsed * rate (render_stretched()).
    double tick = 0.0;
    double rate = 0.0;
    std::size_t elapsed = 0;
    std::size_t anchor_hint = 0;
    // A stretched voice in High quality (high_quality_voice.hpp): its
    // stretcher, and where it is feeding it from. `tick` then does not wrap
    // round the loop; the feeding position counts the loop passes in
    // feed_offset.
    Stretcher* stretcher = nullptr;
    std::int64_t feed_frame = 0; // the next frame of `audio` to feed
    double feed_tick = 0.0;      // its tick in the clip, plus feed_offset
    double feed_offset = 0.0;
    double ratio = 0.0;          // output frames per input frame; 0 until primed
    std::size_t trim = 0;        // output frames still to drop (the start delay)
    bool lead_with_audio = false;
    // A stretched voice, in either mode, that runs at exactly its own speed
    // plays its source directly, whole frame by whole frame, so it is
    // bit-identical to the file (AUD-32). Moving in or out of that takes the
    // fade length, a frame at a time: `direct` counts how far it has come,
    // from 0 (the Stretch mode's sound alone) to the fade length (the
    // source's alone), so a tempo that passes through the clip's own
    // crossfades, along half a cosine, rather than steps (AUD-33). Direct
    // play reads the source `direct_phase` frames before the voice's
    // position: the fraction of a frame the position had when direct play
    // began, so that at its own speed it lands on whole frames, and once the
    // speed changes it moves on smoothly from there. Set on the voice's first render (start_direct()).
    std::size_t direct = 0;
    double direct_phase = 0.0;

    // The declick fades' own gain at `frame`.
    [[nodiscard]] double edge_gain(std::size_t frame) const noexcept EVENFLOW_REALTIME;
    // Moves the gain to `target` over `frames` frames.
    void set_gain_target(double target, std::size_t frames) noexcept EVENFLOW_REALTIME;
    // On the voice's first render, at fractional frame `frame` of its source:
    // direct play from the start if `own_speed`, else none.
    void start_direct(bool own_speed, double frame, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    // For each frame the voice plays, at fractional frame `frame` of its
    // source: moves `direct` one frame towards direct play if `own_speed`,
    // else away from it. Returns the source's share of the sound, exactly 0
    // or 1 at either end, and sets `read` to where to read the source (a whole
    // frame while the share is 1).
    double follow_speed(bool own_speed, double frame, std::size_t fade_frames,
                        double& read) noexcept EVENFLOW_REALTIME;
};

// One sample of `data` (`size` frames long) at fractional frame `position`,
// by cubic interpolation through the four frames around it (Catmull-Rom):
// exact on a straight line, and on a whole frame it returns that frame. Frames
// beyond the data's ends count as the end frame, so the interpolation never
// rings past them; positions outside the data are silent.
[[nodiscard]] double interpolate(const float* data, std::ptrdiff_t size, double position) noexcept
    EVENFLOW_REALTIME;

// Whether a stretched clip whose Anchors last `frames_per_tick` frames a tick
// where it is runs at exactly its own speed at the Transport's
// `ticks_per_frame` (AUD-32): to within a billionth, far wider than the
// rounding in the two numbers. A speed that close to 1 but not on it drifts by
// a frame in a billion (over five hours at 48 kHz), so playing it directly
// repeats or skips one frame in that time; a tempo 0.01 BPM off is ten
// thousand times further.
[[nodiscard]] inline bool at_own_speed(double ticks_per_frame, double frames_per_tick) noexcept
    EVENFLOW_REALTIME
{
    return std::abs(ticks_per_frame * frames_per_tick - 1.0) <= 1.0e-9;
}

// Whether a stretched voice in High quality plays its source directly (AUD-32):
// at its own speed, and not transposed or detuned (AUD-43).
[[nodiscard]] inline bool plays_directly(const StretchPlan& plan, double ticks_per_frame,
                                         double frames_per_tick) noexcept EVENFLOW_REALTIME
{
    return plan.pitch_scale == 1.0 && at_own_speed(ticks_per_frame, frames_per_tick);
}

// A launch or stop waiting for its quantization boundary (TR-12).
struct PendingAction {
    enum class Kind : std::uint8_t { none, launch, stop };
    Kind kind = Kind::none;
    Tick tick = 0; // the boundary: it takes effect on the first sample at or after it
    // For a launch: the clip, whose audio the graph holding the player keeps.
    ClipId clip{};
    const AudioData* audio = nullptr;
    ClipSettings settings;
};

// What one track plays: at most one clip at a time (GRID-2), plus clips that
// were stopped, replaced or removed and are fading out (RT-2). Every fade
// lasts exactly the fade length it was started with, so a voice that began
// fading is silent that many frames later.
//
// A launch or stop may wait for a boundary as a pending action; the track
// has at most one, and a newer launch or stop replaces it (GRID-5). It takes
// effect on the exact sample of its boundary, inside a block.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class TrackPlayer {
public:
    // At once: plays `clip` from its first frame, and the clip playing until
    // now fades out. Drops the pending action.
    void launch(const ClipNode& clip, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // At once: fades out the clip playing, if any. Drops the pending action.
    void stop(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Launches or stops at the first sample at or after tick `boundary`, in
    // place of the pending action.
    void launch_at(const ClipNode& clip, Tick boundary) noexcept EVENFLOW_REALTIME;
    void stop_at(Tick boundary) noexcept EVENFLOW_REALTIME;
    // Fades out every voice whose clip is not among `clips` with the same
    // audio, and drops a pending launch of such a clip: what an edit removed.
    // A clip that is still there but inactive fades out the same way; for the
    // others, the playing one and a pending launch take up the clip's new
    // settings: its gain moves over fade_frames, its end moves (fading out if
    // it now lies behind the position), without a step in the sound (AUD-48).
    void keep_only(std::span<const ClipNode> clips, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;

    // Before rendering a block: finds where in it the pending action's
    // boundary falls, if it does.
    void begin_block(const TransportBlock& block) noexcept EVENFLOW_REALTIME;
    // Adds the next `frames` frames of every voice to `left` and `right`,
    // carrying out the pending action on its sample. A block may be rendered
    // in several calls.
    // `ticks_per_frame` is the Transport's speed over the block: how far
    // stretched clips move on in the clip with each frame.
    void render(double* left, double* right, std::size_t frames, std::size_t fade_frames,
                double ticks_per_frame) noexcept EVENFLOW_REALTIME;

    // The clip playing (not fading out); audio is nullptr if none.
    [[nodiscard]] const Voice& playing() const noexcept { return playing_; }
    [[nodiscard]] const PendingAction& pending() const noexcept { return pending_; }
    // Nothing sounds, and nothing starts in the block begun: rendering adds
    // nothing (SIG-3).
    [[nodiscard]] bool idle() const noexcept
    {
        return playing_.audio == nullptr && due_in_ == not_due
               && std::all_of(fading_.begin(), fading_.end(),
                              [](const Voice& voice) { return voice.audio == nullptr; });
    }

private:
    static constexpr std::size_t not_due = static_cast<std::size_t>(-1);

    void start(ClipId clip, const AudioData* audio, const ClipSettings& settings,
               std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    void update_playing(const ClipSettings& settings, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    void fade_out_playing(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Fades out the stretched clip playing while the same clip fades in from
    // where it is, played as `settings` now say (another Stretch mode, or in
    // High quality other Anchors or another loop).
    void crossfade_playing(const ClipSettings& settings, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    void render_voices(double* left, double* right, std::size_t frames, std::size_t fade_frames,
                       double ticks_per_frame) noexcept EVENFLOW_REALTIME;

    Voice playing_;
    std::array<Voice, 3> fading_{};
    PendingAction pending_;
    // Frames from here until the pending action takes effect, or not_due if
    // not in the block being rendered.
    std::size_t due_in_ = not_due;
};

// A MIDI clip a MIDI Track can play (MID-10): its notes, and the ticks of the
// clip it plays, in ticks from the clip's start. Immutable once compiled.
struct MidiClipNode {
    ClipId id{};
    std::vector<MidiNote> notes; // valid_notes()
    // Where playback begins, and, without a loop, where it ends.
    Tick start = 0;
    Tick region_end = 0;
    // With a loop, playback runs from `start` to loop_end, then repeats from
    // loop_begin to loop_end.
    bool loop = false;
    Tick loop_begin = 0;
    Tick loop_end = 0;
    // An inactive clip does not play when launched (AUD-46).
    bool active = true;
    // Ticks between the boundaries a launch waits for (TR-11); 0 for at once.
    Tick launch_step = 0;

    // Where the part that plays ends: the loop's end, or the region's.
    [[nodiscard]] Tick segment_end() const noexcept { return loop ? loop_end : region_end; }
};

// What one MIDI Track plays: at most one clip at a time (GRID-2), the notes
// sounding from it, and a launch or stop waiting for its boundary (TR-12). A
// note that starts also ends, wherever the clip goes (MID-11): at its own end,
// the clip's end or loop point, a replacement, a stop, or an edit that removes
// the clip.
//
// It follows the transport's ticks, not the sample rate: each event is placed
// on the sample of its tick in the block (TR-6, SYNC-6). The clip it plays is
// found by id in the track's current list of clips every block, so a newer
// graph (RT-2) carries the player over as it is.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class MidiPlayer {
public:
    // At once (at the start of the next block): plays the clip from its start
    // marker, and the clip playing until now ends its notes. Drops the
    // pending action.
    void launch(ClipId clip) noexcept EVENFLOW_REALTIME;
    // At once: ends the clip playing and its notes. Drops the pending action.
    void stop() noexcept EVENFLOW_REALTIME;
    // Launches or stops on tick `boundary`, in place of the pending action.
    void launch_at(ClipId clip, Tick boundary) noexcept EVENFLOW_REALTIME;
    void stop_at(Tick boundary) noexcept EVENFLOW_REALTIME;

    // Plays the ticks of `block` (a stopped transport ends every note), putting
    // each note's start and end on its frame in `out` (SYNC-6, PLG-24). `clips`
    // are the track's clips.
    void render(const TransportBlock& block, std::span<const MidiClipNode> clips,
                BlockNotes& out) noexcept EVENFLOW_REALTIME;

    // The clip playing, if any, and the clip waiting to launch.
    [[nodiscard]] bool is_playing() const noexcept { return playing_; }
    [[nodiscard]] ClipId playing_clip() const noexcept { return clip_; }
    [[nodiscard]] bool has_pending_launch() const noexcept
    {
        return pending_ == Pending::launch;
    }
    [[nodiscard]] ClipId pending_clip() const noexcept { return pending_clip_; }
    // Where the playing clip is, in ticks from its start, at the end of the
    // last block.
    [[nodiscard]] Tick position() const noexcept { return position_; }

private:
    enum class Pending : std::uint8_t { none, launch, stop };
    static constexpr Tick not_sounding = -1;

    void end_note(std::uint8_t pitch, std::uint32_t frame, BlockNotes& out) noexcept
        EVENFLOW_REALTIME;
    void end_all(std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME;
    void begin_clip(const MidiClipNode& clip, Tick at) noexcept EVENFLOW_REALTIME;

    Pending pending_ = Pending::none;
    // Counted in ticks of the transport: a pending launch with a boundary of
    // the lowest tick takes effect at the start of the next block.
    Tick pending_tick_ = 0;
    ClipId pending_clip_{};
    bool stop_requested_ = false;

    bool playing_ = false;
    ClipId clip_{};
    // The tick of the clip that falls on transport tick `anchor_transport_`:
    // the clip is at anchor_clip_ + (tick - anchor_transport_) at any tick
    // until it loops, which starts a new anchor.
    Tick anchor_clip_ = 0;
    Tick anchor_transport_ = 0;
    std::size_t next_note_ = 0;
    Tick position_ = 0;

    // The notes sounding: the transport tick each ends on, or not_sounding.
    std::array<Tick, MidiNote::max_pitch + 1U> ends_at_ = make_not_sounding();
    std::uint32_t sounding_ = 0;

    static constexpr std::array<Tick, MidiNote::max_pitch + 1U> make_not_sounding() noexcept
    {
        std::array<Tick, MidiNote::max_pitch + 1U> notes{};
        for (Tick& tick : notes) {
            tick = not_sounding;
        }
        return notes;
    }
};

// A track's mixer strip as the UI thread sets it and the audio thread reads
// it. Each field is its own atomic, so a block may see a pan from a moment
// after its volume; the ramps hide that.
struct MixerSettings {
    std::atomic<double> gain{1.0}; // volume as a linear gain (MIX-1)
    std::atomic<double> pan{0.0};  // -1 to +1 (MIX-2)
    std::atomic<bool> mute{false}; // MIX-3
    std::atomic<bool> solo{false}; // MIX-4
    static_assert(std::atomic<double>::is_always_lock_free);
    static_assert(std::atomic<bool>::is_always_lock_free);
};

// Where a mix is built: Main's 64-bit accumulators, each holding at least
// `frames` samples, and the threads that render the tracks (RT-3).
// `meter_slot_frames` is the RMS window's slot length for the device's rate
// (LevelMeter).
struct MixBus {
    double* left = nullptr;
    double* right = nullptr;
    WorkerPool* pool = nullptr;
    std::size_t meter_slot_frames = 1;
};

// The Sandboxes that have work in the device block being rendered, and where
// each is in the block's rounds (see the top of this file). Audio thread only.
// A fixed array, so nothing allocates (RT-1): more Sandboxes than `capacity`
// with work in one block is more than the engine takes, and the chains that
// would need the surplus ones play silence.
class BlockSandboxes {
public:
    static constexpr std::size_t capacity = 128;

    struct Turn {
        Sandbox* sandbox = nullptr;
        // Its block is begun in this round: chains may be added, and then it is
        // submitted and waited for.
        bool open = false;
        // It has not finished an earlier block, or missed one of this block:
        // its plugins play silence for the rest of the block.
        bool late = false;
    };

    // A block of `frames` frames begins: no Sandbox has work yet.
    void begin_block(std::uint32_t frames) noexcept EVENFLOW_REALTIME
    {
        frames_ = frames;
        count_ = 0;
    }
    // A round begins: every Sandbox's block is closed.
    void begin_round() noexcept EVENFLOW_REALTIME
    {
        for (std::size_t n = 0; n < count_; ++n) {
            turns_[n].open = false;
        }
    }
    // The Sandbox to add a chain's run to in this round, its block begun the
    // first time it is asked for in the round. Null if it is late (a Sandbox
    // that is not done with an earlier block is not waited for, ADR 0014), or
    // there is no room for it.
    [[nodiscard]] Sandbox* open(Sandbox& sandbox) noexcept EVENFLOW_REALTIME
    {
        Turn* turn = nullptr;
        for (std::size_t n = 0; n < count_ && turn == nullptr; ++n) {
            turn = turns_[n].sandbox == &sandbox ? &turns_[n] : nullptr;
        }
        if (turn == nullptr) {
            if (count_ == capacity) {
                return nullptr;
            }
            turn = &turns_[count_++];
            *turn = Turn{.sandbox = &sandbox, .open = false, .late = false};
        }
        if (turn->late) {
            return nullptr;
        }
        if (!turn->open) {
            if (!sandbox.begin_block(frames_)) {
                turn->late = true;
                return nullptr;
            }
            turn->open = true;
        }
        return &sandbox;
    }
    [[nodiscard]] std::span<Turn> turns() noexcept EVENFLOW_REALTIME
    {
        return {turns_.data(), count_};
    }

private:
    std::array<Turn, capacity> turns_{};
    std::size_t count_ = 0;
    std::uint32_t frames_ = 0;
};

// A plugin in a track's chain (TRK-1).
struct PluginNode {
    DeviceId id{};
    // Null: missing, or it did not load; the track then plays silence (PLG-50).
    // Also null while `loading`.
    std::shared_ptr<HostedPlugin> plugin;
    // Whether it is the track's Instrument.
    bool is_instrument = false;
    // Switched off (TRK-3): it is given no block, and its input passes through.
    // The instance stays loaded and held, so switching it on needs no load.
    bool enabled = true;
    // Still being loaded off the audio thread (PLG-13): until it is ready the
    // device is left out of the chain and its input passes through (TRK-3).
    bool loading = false;
    struct Playing {
        // Whether it was posted as missing: once is enough.
        bool reported = false;
    };
    Playing playing{};
    // Which run of its track's chain it is in (see the top of this file): the
    // runs are numbered from 0, in chain order. Only plugins that run have one.
    std::uint32_t run = 0;
    // Its parameters that are Destinations.
    std::vector<PluginParameters::Modulated> modulated{};
    // What it reports, in frames, skipped or not (PLG-40).
    std::uint32_t latency = 0;

    // Not run in this graph: switched off, or not loaded yet. Its input
    // passes through unchanged.
    [[nodiscard]] bool skipped() const noexcept { return !enabled || loading; }
    // Run in this graph's chain.
    [[nodiscard]] bool runs() const noexcept { return !skipped() && plugin != nullptr; }
    // Should run but cannot: not installed, or it would not load (PLG-50).
    [[nodiscard]] bool missing() const noexcept { return !skipped() && plugin == nullptr; }
};

// A MIDI Track's pitch and gate device as compiled (CV-10): its settings, the
// CV lines each voice's outputs go to, its voices and what they put out.
struct PitchGateNode {
    // The index in RenderGraph::cv_lines() of the CV output each output is
    // assigned to, or none: unassigned, or an output the settings do not mark
    // (it is then not sent, CV-10).
    static constexpr std::ptrdiff_t no_line = -1;
    struct VoiceLines {
        std::ptrdiff_t pitch = no_line;
        std::ptrdiff_t gate = no_line;
        std::ptrdiff_t velocity = no_line;
    };
    // What a voice puts out in the frames being rendered, as PitchGateVoice writes
    // it, and its places in RenderGraph::destinations_ (CV-17): three Sources and
    // a Destination, the semitones added to its pitch.
    struct Rendered {
        std::vector<double> pitch_volts;
        std::vector<double> pitch; // as a Source
        std::vector<double> gate;
        std::vector<double> velocity;
        DestinationValues::SourceIndex pitch_source = 0;
        DestinationValues::SourceIndex gate_source = 0;
        DestinationValues::SourceIndex velocity_source = 0;
        DestinationValues::Index added_pitch = 0;
    };

    explicit PitchGateNode(const PitchGateDevice& device)
        : settings(device), voices(device.voices.size(), device.allocation)
    {
    }

    PitchGateDevice settings;
    // One for each voice, in voice order.
    std::vector<VoiceLines> lines;
    std::vector<Rendered> rendered;
    // Each voice's held notes, gate and retrigger countdown: what this node is
    // doing, which the track's device in the next graph takes over. Not a plain
    // `playing`, because an edit can change how many voices there are.
    PitchGateVoices voices;
};

// A clock output device as compiled (CV-30): its settings, the CV lines its
// outputs go to, and the pulses in progress, which an edit neither cuts short
// nor starts again.
//
// A pulse starts on the first frame at or after the tick of each subdivision of
// the quarter note, from the transport's tick range, so it stays on the music
// through tempo changes (CV-30). A reset pulse starts on the first frame of a
// block that playing starts with (CV-32). Only the frames left of the two pulses
// are state.
struct ClockNode {
    static constexpr std::ptrdiff_t no_line = PitchGateNode::no_line;

    DeviceId id{};
    ClockDevice settings;
    // The index in RenderGraph::cv_lines() of each CV output it sends to, or none.
    std::ptrdiff_t line = no_line;
    std::ptrdiff_t reset_line = no_line;
    std::ptrdiff_t run_line = no_line;
    struct Playing {
        // Frames of the pulse in progress still to go, counted from the next frame.
        std::uint32_t high_left = 0;
        std::uint32_t reset_left = 0; // the same of the reset pulse
    };
    Playing playing{};

    // Audio thread: adds the voltages of the `count` frames of the device block
    // from frame `first` on to the clock, reset and run outputs, one voltage a
    // frame (clock[0] is frame `first`); null adds nothing but still advances the
    // pulse. Nothing is added while the transport is stopped (CV-32, CV-33).
    void render(const TransportBlock& transport, std::size_t first, std::size_t count,
                double seconds_per_frame, double* clock, double* reset,
                double* run) noexcept EVENFLOW_REALTIME;

private:
    void render_pulses(const TransportBlock& transport, std::size_t first, std::size_t count,
                       double seconds_per_frame, double* volts) noexcept EVENFLOW_REALTIME;
    void render_reset(bool starts, std::size_t count, double seconds_per_frame,
                      double* volts) noexcept EVENFLOW_REALTIME;
    // How many frames a pulse stays high when the pulse period is `period_frames`
    // long (CV-31): its width, at least one frame. render() cuts it short where
    // the next pulse comes first, so that the output is low in between.
    [[nodiscard]] std::uint32_t width_frames(double period_frames,
                                             double seconds_per_frame) const noexcept
        EVENFLOW_REALTIME;
};

// Where a track's sound comes from in the block being rendered.
enum class PluginChain : std::uint8_t {
    none,   // it has no plugins running in this graph: its clips, as they are
    sent,   // its clips or notes went to the Sandbox; the sound is the chain's output
    silent, // its chain cannot play: a missing plugin, or a late Sandbox
};

// What a track is doing: all that goes on across an edit (RT-2), apart from
// what its devices hold themselves.
struct TrackPlaying {
    // An Audio Track's clips playing; idle on a MIDI Track.
    TrackPlayer player;
    // A MIDI Track's clips playing, the notes previewed on it, and what sounds
    // of these and of its input.
    MidiPlayer midi_player;
    NotePreviews previews;
    TrackNotes notes;
    // What it heard of the MIDI input ports in the last block.
    HeardMidi hearing;
    // What pan, mute and solo do to the track's left and right output. Its volume
    // comes on top, from the graph's DestinationValues.
    GainRamp left_gain;
    GainRamp right_gain;
    // The level of what the track adds to Main, after its strip (MIX-5): the
    // audio thread measures it and publishes it after each block.
    LevelMeter meter;

    // What the UI sees, as of the last block: the level; the id of the clip
    // playing (0 for none; Project ids start at 1) and its position; and the id of
    // the clip waiting to launch (0 for none).
    PublishedLevel level;
    Published<std::uint64_t> clip;
    Published<std::size_t> position;
    Published<std::uint64_t> pending;
};

// A track's part of the block being rendered, each buffer at least as long as
// the longest block (RenderGraph::reserve_block()). Only the thread rendering
// the track writes it; the audio thread adds it into Main afterwards.
struct TrackBlock {
    // Where the sound comes from, and the last plugin of the chain sent to its
    // Sandbox so far (PluginChain::sent), whose output is the track's sound once
    // the last run is done, and the input of the next run before that.
    PluginChain chain = PluginChain::none;
    const HostedPlugin* chain_tail = nullptr;
    // The track's sound before its strip, and the strip's gains for its first
    // `mixed` frames, the rest being silenced. The gains are `ramp_*` sample by
    // sample for the first `ramped` frames, then `settled_*`.
    std::vector<double> out_left;
    std::vector<double> out_right;
    std::vector<double> ramp_left;
    std::vector<double> ramp_right;
    double settled_left = 0.0;
    double settled_right = 0.0;
    std::size_t ramped = 0;
    std::size_t mixed = 0;
};

struct TrackNode {
    TrackId id{};
    TrackKind kind = TrackKind::audio;
    // An Audio Track's clips; a MIDI Track has none.
    std::vector<ClipNode> clips;
    // A MIDI Track's clips, and where it sends its notes (TRK-12).
    std::vector<MidiClipNode> midi_clips;
    MidiDestination midi_destination;
    // What a MIDI Track hears of the input ports while its monitor is on, and
    // when that is (TRK-10, TRK-11).
    HeardMidi midi_input;
    MidiMonitor midi_monitor = MidiMonitor::automatic;
    // The track's plugins, in chain order (TRK-1, PLG-11): a MIDI Track's
    // Instrument, then the effects. A MIDI Track without one has none.
    std::vector<PluginNode> plugins;
    // How many runs the chain has (PluginNode::run): 0 if nothing of it runs.
    std::uint32_t plugin_runs = 0;
    // The notes on their way to the Instrument, plugins.front(): null without
    // one, or if it did not load. Kept while the Instrument is switched off
    // (its notes are then dropped, and the ends owed to it wait).
    std::unique_ptr<InstrumentNotes> instrument_notes;
    // A MIDI Track's pitch and gate device, in place of an Instrument (CV-10):
    // null without one. It has no plugin, so the track has no chain.
    std::unique_ptr<PitchGateNode> pitch_gate;
    // The track's clock output devices (CV-30), on an Audio or a MIDI Track.
    std::vector<ClockNode> clocks;
    // The track's volume among the graph's DestinationValues (MIX-6).
    DestinationValues::Index volume = 0;
    // Set by the UI thread at any time (RenderGraph::set_mixer()).
    MixerSettings mixer;

    TrackPlaying playing;
    TrackBlock block;
    // Holds the track's sound back until it is as late as the latest chain's
    // (LAT-1).
    DelayLine<2> delay;

    // Whether this graph runs the plugins: a newer graph that takes the track
    // over runs them from then on, so no instance runs twice in a block.
    bool plugins_live = true;
    // An edit took the Instrument away, or the track while its sound was held
    // back, so this graph, being replaced, fades the track out (RT-2).
    bool leaving = false;

    // What its plugins report together, and how much of that the ones that run
    // add themselves, in frames.
    [[nodiscard]] std::size_t reported_latency() const noexcept
    {
        std::size_t frames = 0;
        for (const PluginNode& plugin : plugins) {
            frames += plugin.latency;
        }
        return frames;
    }
    [[nodiscard]] std::size_t running_latency() const noexcept
    {
        std::size_t frames = 0;
        for (const PluginNode& plugin : plugins) {
            frames += plugin.runs() ? plugin.latency : 0;
        }
        return frames;
    }

    // Whether this graph runs something in the Sandbox for the track: it holds
    // the plugins (plugins_live) and at least one of them is not skipped. A
    // track whose plugins are all switched off or still loading plays its
    // clips as they are.
    [[nodiscard]] bool has_chain() const noexcept
    {
        if (!plugins_live) {
            return false;
        }
        for (const PluginNode& plugin : plugins) {
            if (!plugin.skipped()) {
                return true;
            }
        }
        return false;
    }

    // Audio thread, after each block: publishes which clips play and wait.
    void publish_clips() noexcept EVENFLOW_REALTIME;

    // Audio thread: goes on from where the same track is in the graph being
    // replaced, and fades out the clips no longer on it. `old` keeps only what
    // it has to fade out itself: an Instrument that is gone.
    void take_over_from(TrackNode& old, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
};

// Gives the audio a clip plays: the clip's own, or a copy converted to the
// device's sample rate (AUD-5).
using AudioSelector =
    std::function<std::shared_ptr<const AudioData>(const std::shared_ptr<const AudioData>&)>;

// Gives the stretchers of a track that holds a clip in High quality (AUD-30),
// the same for the track and pitch setting (AUD-43) in every graph; or null, and the clip plays with
// Repitch.
using StretcherSelector =
    std::function<std::shared_ptr<StretcherPool>(TrackId, const PitchSetting&)>;

// Gives the instance that plays a plugin in a chain, or null if it cannot play,
// or says it is still loading (PluginHost::resolve()).
using PluginResolver = std::function<ResolvedPlugin(const PluginDevice&)>;

// What a Scene launch does to one track: launches the clip at index `clip`
// in the track's list, stops the track, or leaves it alone.
struct SceneEntry {
    static constexpr std::size_t stop = static_cast<std::size_t>(-1);
    static constexpr std::size_t skip = static_cast<std::size_t>(-2); // an inactive clip
    std::size_t track = 0; // index in the graph's tracks
    std::size_t clip = stop;
};

struct SceneNode {
    SceneId id{};
    std::vector<SceneEntry> entries;
};

// What goes out of one CV output (CV-20): the voltage the CV level devices
// aimed at it add up to, as the sample value that is written to every frame
// of the channel, clamped to the output's span (CV-4). Fixed when the graph is
// compiled; the audio thread only reads it, apart from `playing`.
//
// A line that pitch and gate or clock output devices send to (`dynamic`) has a voltage that
// changes from sample to sample: the devices' voltages add to `volts`, and each
// sample goes through the same calibration, span and clamp (sample_for(),
// CV-2..CV-5). It is held in `scratch` for a run of frames before it is written.
struct CvLine {
    std::uint32_t channel = 0;
    double volts = 0.0;      // the sum of the CV level devices' levels, unmodulated
    double span_volts = default_cv_span_volts;
    float sample = 0.0f;     // volts over the span, clamped to -1..+1
    bool clipping = false;   // not dynamic, and volts is beyond what the output can produce
    CvCalibration calibration;
    // The raw voltage the output is held at for calibration, if any (CV-3).
    std::optional<double> test_volts;
    // Its voltage changes from frame to frame: a pitch and gate device or a
    // clock output device sends to it, or modulation moves a CV level on it.
    bool dynamic = false;
    std::vector<double> scratch;
    // In the frames being rendered, modulation asked a CV level for more than
    // the span.
    bool level_clipped = false;
    struct Playing {
        // Whether the clipping was already posted as a problem, so that an edit
        // that leaves it clipping does not post it again.
        bool reported = false;
        // Frames left in which a dynamic line still shows that it clipped, so
        // that a single clipped sample is not gone before it is seen.
        std::size_t clip_hold = 0;
        // For the UI: a dynamic line clipped lately.
        Published<bool> dynamic_clipping;
    };
    Playing playing{};

    // The sample for a voltage requested of the output: corrected by its
    // calibration (CV-3) and clamped to the span, with `clipped` telling
    // whether it had to be (CV-4). A held test level is raw.
    [[nodiscard]] float sample_for(double requested_volts, bool& clipped) const noexcept
        EVENFLOW_REALTIME
    {
        const double asked = test_volts ? *test_volts
                                        : (requested_volts - calibration.offset_volts)
                                              / calibration.gain;
        clipped = std::abs(asked) > span_volts;
        return static_cast<float>(std::clamp(asked, -span_volts, span_volts) / span_volts);
    }
    // Clipping now, as far as the UI can tell.
    [[nodiscard]] bool is_clipping() const noexcept
    {
        return clipping || playing.dynamic_clipping.read();
    }
};

// A CV level device that sends to a CV output (CV-20). Its level is a
// Destination, in volts across the output's span.
struct CvLevelNode {
    DeviceId id{};
    std::size_t line = 0; // the index in RenderGraph::cv_lines()
    DestinationValues::Index level = 0;
};

class RenderGraph {
public:
    // Compiles the Project's tracks and clips; each clip plays the audio
    // `select` returns for its own, each CV level device sends to the CV
    // output of `cv_outputs` it names (a device naming none is not sent), and
    // each MIDI Track sends to the MIDI output port of `midi_ports` that its
    // output names, and hears the ones of `midi_inputs` its input asks for, a
    // port's position in its list being its index (TRK-10, TRK-12).
    // Each track's plugins play the instances `resolve` gives (none: every
    // plugin is missing), and an Audio Track's clips in High quality play
    // through the stretchers `stretchers` gives for the track (none: they play
    // with Repitch). UI thread; allocates.
    RenderGraph(const Project& project, const AudioSelector& select,
                std::span<const CvOutput> cv_outputs = {},
                std::span<const std::string> midi_ports = {},
                std::span<const MidiInputPort> midi_inputs = {},
                const PluginResolver& resolve = {}, const StretcherSelector& stretchers = {});

    [[nodiscard]] std::span<TrackNode> tracks() noexcept { return tracks_; }
    // One for each CV output, in the order the outputs were given (CV-1).
    [[nodiscard]] std::span<CvLine> cv_lines() noexcept { return cv_lines_; }
    [[nodiscard]] std::span<const CvLine> cv_lines() const noexcept { return cv_lines_; }
    // The CV level devices that send to one of them.
    [[nodiscard]] std::span<const CvLevelNode> cv_levels() const noexcept { return cv_levels_; }
    // The Project's time signature when compiled (TR-5).
    [[nodiscard]] const TimeSignature& time_signature() const noexcept { return time_signature_; }
    // Ticks between the boundaries a track's stop control waits for: the
    // Project's launch quantization (GRID-3); 0 for at once.
    [[nodiscard]] Tick stop_step() const noexcept { return stop_step_; }
    // Audio thread: launches Scene `scene` as one action (GRID-10, GRID-11):
    // every launch and stop waits for the same boundary, counted from tick
    // `first_tick` with the Project's launch quantization, or happens at
    // once if there is none. Does nothing for an unknown Scene.
    void launch_scene(SceneId scene, Tick first_tick, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    // Copies the mixer's settings from `project` to this graph's tracks, found
    // by id, and to Main. UI thread, any time, even while the graph plays: it
    // only stores to atomics. A track the graph does not have is skipped (it
    // needs a new graph first, see Engine::update()).
    void set_mixer(const Project& project) noexcept;
    // Audio thread: whether any track is soloed (MIX-4).
    [[nodiscard]] bool any_solo() const noexcept EVENFLOW_REALTIME;

    // UI thread, while the graph is not played or before it is handed over:
    // makes room in every track for blocks of up to `frames` frames.
    // Allocates.
    void reserve_block(std::size_t frames);

    // UI thread, while the graph is not played: silences what its delay lines
    // hold.
    void clear_delays() noexcept;
    // How late the graph's sound is at its outputs, in frames: what the chain
    // with the most latency reports (LAT-1).
    [[nodiscard]] std::size_t latency() const noexcept EVENFLOW_REALTIME { return latency_; }
    // Audio thread, once for each `frames` frames: makes the metronome's click
    // as late as the tracks (LAT-1).
    void delay_click(double* click, std::size_t frames, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;

    // Audio thread, before anything else of the next `frames` frames: runs the
    // modulation and works out every Destination's value for them (MOD-13), which
    // the functions below then read. They are those of the device block from frame
    // `first` on, after render_midi(): every pitch and gate device's voices are
    // rendered for them, whether or not their outputs go anywhere.
    // `seconds_per_frame` turns the retrigger gap into frames, too.
    void run_modulation(std::size_t first, std::size_t frames, double seconds_per_frame,
                        std::size_t ramp_frames) noexcept EVENFLOW_REALTIME;
    // Any thread: a Destination's value at the last frame run, in its own units,
    // or nothing while no modulation moves it (MOD-6).
    [[nodiscard]] std::optional<double>
    modulated(const ModulationDestination& destination) const noexcept
    {
        return destinations_.modulated(destination);
    }

    // Audio thread: renders `frames` frames of every track, in parallel on
    // `bus.pool` (none: on this thread), and adds them to `bus.left` and
    // `bus.right`, each through its strip's volume, pan, mute and solo
    // (`any_solo` is the answer for the graph in play). The tracks are added
    // in order, each product and sum in 64 bits (SIG-4); nothing is limited
    // (SIG-2). Gains change over `ramp_frames` frames. Each track's level, as
    // it adds to the sum, is measured and published (MIX-5). `frames` is at
    // most what reserve_block() made room for.
    void mix_tracks(const MixBus& bus, std::size_t frames, bool any_solo,
                    std::size_t fade_frames, std::size_t ramp_frames,
                    double ticks_per_frame) noexcept EVENFLOW_REALTIME;
    // Audio thread, once a block, before mix_tracks(): renders the next
    // `frames` frames of each track with plugins into the track's own buffers,
    // in parallel on `bus.pool` (RT-3), and decides whose chain can play: one
    // with a missing plugin cannot, and plays silence (its notes are dropped).
    // A MIDI Track's clips play nothing here: its Instrument gets silence.
    // Returns whether any chain is to be sent.
    bool prepare_plugins(const MixBus& bus, std::size_t frames, std::size_t fade_frames,
                         double ticks_per_frame) noexcept EVENFLOW_REALTIME;
    // Audio thread, after prepare_plugins(), for round 0, 1, 2... of the block:
    // adds the `round`-th run of each chain that is still to play to its
    // Sandbox's block, opened through `sandboxes` for the device block's frames
    // from `first` on, with the plugins' parameter values and modulation (PLG-23). Round 0 hands over the chain's audio, or the notes for
    // its Instrument; a later round takes the output of the run before, which
    // the last round's wait has made ready. A chain whose Sandbox is late plays
    // silence (PLG-12). Returns whether any chain has more runs for a later
    // round.
    bool send_plugins(std::uint32_t round, BlockSandboxes& sandboxes, std::size_t first,
                      std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Audio thread: `sandbox` missed the block in `round`, so the chains that
    // had a run in it then play silence (PLG-12). The others play on.
    void plugins_late(std::uint32_t round, const Sandbox& sandbox) noexcept EVENFLOW_REALTIME;

    // Audio thread, once a device block: plays the MIDI Tracks' notes of the
    // ticks of `block` into `ports` (SYNC-6), or to their Instruments with the
    // block's send_plugins() (PLG-24), with those of `live`, what came in, that
    // each track hears while `selected` is the selected track (MID-40). A
    // stopped transport ends the clips' notes.
    void render_midi(const TransportBlock& block, std::span<const LiveMidiEvent> live,
                     TrackId selected, std::span<MidiBuffer* const> ports) noexcept
        EVENFLOW_REALTIME;

    // Audio thread: ends every sounding MIDI note at the block's first frame,
    // and drops the gates of the pitch and gate devices (CV-7).
    void silence_midi(std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME;

    // Audio thread, for each run of `count` frames of a device block from
    // frame `first` on, after run_modulation() for the same: writes the
    // dynamic CV lines into `outputs` (indexed by channel), a voltage for each
    // frame, through the calibration and span (CV-5). `count` is at most what
    // reserve_block() made room for.
    // The clock output devices' pulses (CV-30) are added on the same lines, from
    // the ticks of `transport`.
    void render_cv(const TransportBlock& transport, std::span<float* const> outputs,
                   std::size_t first, std::size_t count, double seconds_per_frame) noexcept
        EVENFLOW_REALTIME;

    // Audio thread: scales the first `frames` frames of Main's sum by Main's
    // volume (MIX-7).
    void apply_main_volume(double* left, double* right, std::size_t frames,
                           std::size_t ramp_frames) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] TrackNode* find(TrackId id) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] const TrackNode* find(TrackId id) const noexcept EVENFLOW_REALTIME;

    // Audio thread, as this graph replaces `previous`: each track found in
    // both takes over its playback from `previous` and fades out the clips no
    // longer on it; every track of `previous` not here (a removed track) fades
    // out where it is, and the audio thread keeps rendering `previous` until
    // it is silent. So does a track whose Instrument is no longer here (RT-2),
    // unless plugins of its chain still are: those this graph runs.
    void take_over_from(RenderGraph& previous, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;

private:
    // Renders the voices of every pitch and gate device, and hands what they put
    // out to the modulation (CV-17).
    void render_voices(std::size_t first, std::size_t frames,
                       double seconds_per_frame) noexcept EVENFLOW_REALTIME;
    // Works out the latency to compensate, gives every path its delay, and tells
    // the modulation how late the audio is at each Destination (MOD-14). CV is not
    // compensated yet, so a CV level is not late.
    void compensate_latency();
    // Makes the lines dynamic whose CV levels modulation moves (MOD-13).
    void follow_modulated_levels() noexcept EVENFLOW_REALTIME;

    // Sized once at compile time: TrackNode holds atomics, so it never moves.
    std::vector<TrackNode> tracks_;
    std::vector<SceneNode> scenes_;
    std::vector<CvLine> cv_lines_;
    std::vector<CvLevelNode> cv_levels_;
    // The modulation, and the value of every Destination there is.
    DestinationValues destinations_;
    std::atomic<double> main_gain_{1.0};
    GainRamp main_ramp_;
    std::size_t latency_ = 0;
    DelayLine<1> click_delay_;
    // A newer graph has taken over: this one only fades out, and plays no
    // notes.
    bool replaced_ = false;
    TimeSignature time_signature_;
    Tick stop_step_ = 0;
};

} // namespace evenflow::engine
