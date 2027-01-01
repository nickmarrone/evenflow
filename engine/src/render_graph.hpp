// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The render graph: what the audio thread plays, compiled from the Project on
// the UI thread (graph_builder.hpp) and handed over whole (ADR 0007, RT-2). Its structure (the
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
// stopping a track, so the audio thread only counts ticks. Each track's
// TrackLaunches decides from those when a launch or a stop takes effect.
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
// An Audio Track's effects, and a MIDI Track's Instrument and the effects after it,
// are its Chain (chain.hpp), which plays the track's sound, or its Instrument's notes
// (PLG-24), in steps. Where plugins run in their Sandboxes, those are rounds that the
// BlockRenderer takes all the chains through together, between begin_chains() and
// mix_tracks().
//
// A Group (GRP-1) is a track whose sound is the sum of the tracks in it, so it
// needs them done first. The tracks therefore render in stages (mix_routes.hpp),
// and each of these steps is for the tracks of one stage: the next begins when
// their sound is there, its chains in rounds of their own.
//
// The effects on Main (MIX-7) are one more Chain, whose input is the sum of the
// tracks in no Group, so it plays once they are done (MainNode).
//
// All that goes into one sum, a Group's or Main's, arrives there as late as the
// latest of it (LAT-1), fixed when the graph is compiled: a track is late by what its
// Chain reports, which a Group adds to what it takes in, and a delay line between the
// Chain and the strip makes up the rest. That covers a plugin that is skipped too, as
// it counts as reporting its latency though it adds none (TRK-3). What Main's Chain
// reports comes on top, with a delay line of its own after it. The metronome, which
// does not go through that Chain, is as late as Main.
// The strip's gains and the meter come after the delay, so they answer at once.
// So does a CV output: what its pitch and gate and clock devices put out waits
// there, and so does what modulation adds to a CV level, but not the level's own
// control (CV-6). The notes to the MIDI ports wait in the Engine (MidiDelay).
//
// The tracks render in parallel on the engine's WorkerPool (RT-3), one task
// per track: each renders its clips, its strip's gains and its meter into
// buffers of its own, touching nothing that another of its stage writes. A Group's
// task adds its tracks in track order, and so does the audio thread for Main, so
// the mix is the same sample for sample however many threads rendered it (SIG-4).
// Everything that touches the Sandboxes, the MIDI ports or the graph as a whole
// stays on the audio thread.

#include <evenflow/engine/controller_mapping.hpp>
#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/clearing.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/cv_clock.hpp>
#include <evenflow/engine/outboard.hpp>
#include <evenflow/engine/delay_line.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/level_meter.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/held_back.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/midi_ports.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/published.hpp>
#include <evenflow/engine/performance_monitor.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/transport.hpp>
#include <evenflow/engine/voltage_delay.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include "chain.hpp"
#include "clip_player.hpp"
#include "device_input.hpp"
#include "mix_routes.hpp"
#include "pace.hpp"
#include "hardware_notes.hpp"
#include "pitch_gate_voices.hpp"
#include "send_node.hpp"
#include "strip_gains.hpp"
#include "note_effects.hpp"
#include "taken_notes.hpp"
#include "track_notes.hpp"
#include "track_player.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace evenflow::engine {

// A track's mixer strip as the UI thread sets it and the audio thread reads
// it. Each field is its own atomic, so a block may see a pan from a moment
// after its volume; the ramps hide that.
struct MixerSettings {
    std::atomic<double> gain{1.0}; // volume as a linear gain (MIX-1)
    std::atomic<double> pan{0.0};  // -1 to +1 (MIX-2)
    std::atomic<bool> mute{false}; // MIX-3
    std::atomic<bool> solo{false}; // MIX-4
    std::atomic<bool> solo_safe{false}; // MIX-13
    std::atomic<CrossfadeSide> side{CrossfadeSide::none}; // XFD-1
    std::atomic<CrossfadeCurve> curve{CrossfadeCurve::even_power}; // Main's, for each
    static_assert(std::atomic<double>::is_always_lock_free);
    static_assert(std::atomic<bool>::is_always_lock_free);
};

// Where a mix is built: Main's 64-bit accumulators, each holding at least
// `frames` samples, the threads that render the tracks (RT-3), and who is told
// what the audio thread's time goes on.
// `meter_slot_frames` is the RMS window's slot length for the device's rate
// (LevelMeter).
struct MixBus {
    double* left = nullptr;
    double* right = nullptr;
    WorkerPool* pool = nullptr;
    PerformanceMonitor& performance;
    std::size_t meter_slot_frames = 1;
    DeviceInputs inputs{};
    std::size_t whole_frames = 0; // of a device's block, of which this can be a part
};

class RenderGraph;
struct TrackNode;

// The notes of a MIDI Track that something else than its clips makes in the block: CV (TOOL-51),
// or another track whose notes are such (TRK-26). They are dealt as soon as what makes them is
// known, in the middle of the modulation's run.
struct LateNotes final : SourceFeed {
    LateNotes(RenderGraph& in, TrackNode& of) : graph(in), track(of) {}

    // Notes that the patch makes for it: those of its jacks, or of a module by a cable; and which
    // of them sound.
    struct Made {
        std::uint64_t by = 0; // the id of the cable, or of the track for its jacks
        DestinationValues::NotesIndex notes = 0;
        std::bitset<MidiNote::max_pitch + 1U> held{};
    };

    RenderGraph& graph;
    TrackNode& track;
    // What has to be known: what is made for it, and for the tracks before it.
    DestinationValues::Needs needs;
    std::vector<Made> made;
    // What still has to end, of a cable that was taken out.
    std::bitset<MidiNote::max_pitch + 1U> ended{};
    NoteTape tape; // those notes of the block
    bool dealt = false; // in this device block
    bool due = false;   // in the frames being rendered

    [[nodiscard]] bool sounds(std::size_t pitch) const noexcept EVENFLOW_REALTIME
    {
        return std::ranges::any_of(made, [pitch](const Made& each) noexcept EVENFLOW_REALTIME {
            return each.held[pitch];
        });
    }
    void take_over_from(const LateNotes& old) noexcept EVENFLOW_REALTIME;
    void feed() noexcept EVENFLOW_REALTIME override;
};

// What plays a Layer beside the notes of its track, or a module (TOOL-51): the notes cables that
// go there, and the notes that CV makes. Those are dealt once a device block; as those of
// LateNotes are where they need a value of the modulation, and else before it.
struct HeardNotes final : SourceFeed {
    HeardNotes(RenderGraph& in, const NotesInput& at) : graph(in), input(at) {}

    // Who plays the notes, as an Instrument tells players apart: by the id of the cable, or of
    // the input for those of its jacks.
    struct From {
        TrackId player{};
        TrackNode* track = nullptr;
        // Without one: those that the patch makes, by its jacks or in a module.
        DestinationValues::NotesIndex made = 0;
        std::bitset<MidiNote::max_pitch + 1U> held{};
    };

    RenderGraph& graph;
    NotesInput input;
    std::vector<From> from;
    DestinationValues::Needs needs; // as those of LateNotes
    // Where they go: to a module, or to what is in the Layer, with the zones from that Layer in.
    std::optional<DestinationValues::SourceIndex> module;
    std::vector<TrackInstrument> instruments;
    std::vector<TrackVoices> voices;
    // What the voices still have to end, of a cable that was taken out.
    std::bitset<MidiNote::max_pitch + 1U> ended{};
    bool dealt = false; // in this device block

    void feed() noexcept EVENFLOW_REALTIME override;
};

// The MIDI effects of a Layer (MFX-1). They take what gets past its zones, and play what is
// behind them in the Layer. Like HeardNotes they do so once a device block: before the
// modulation runs, or else once all that they need of it is known.
struct LayerNotes final : SourceFeed {
    LayerNotes(RenderGraph& in, TrackNode& of, LayerId at) : graph(in), track(of), layer(at)
    {
        taken.prepare();
    }

    RenderGraph& graph;
    TrackNode& track;
    LayerId layer;
    // As those of a TrackInstrument, this Layer the last of them.
    std::vector<NoteZones> through;
    std::vector<LayerId> layers;
    NoteEffects effects;
    TakenNotes taken;
    // What is behind them, with the zones from there in, and what sounds in it.
    std::vector<TrackInstrument> instruments;
    std::vector<TrackVoices> voices;
    std::bitset<MidiNote::max_pitch + 1U> sounding{};
    std::vector<SourceFeed*> late;
    DestinationValues::Needs needs;
    bool dealt = false;
    // They came with an edit: the voices behind them have what was played before.
    bool fresh = true;

    // By which an Instrument tells their notes from others', those of a cable to the Layer too.
    [[nodiscard]] TrackId player() const noexcept EVENFLOW_REALTIME
    {
        return TrackId{static_cast<std::uint64_t>(layer) | (std::uint64_t{1} << 63U)};
    }
    void feed() noexcept EVENFLOW_REALTIME override;
};

// A MIDI Track's pitch and gate device as compiled (CV-10): its settings, the
// CV lines each voice's outputs go to, its voices and what they put out.
struct PitchGateNode final : SourceFeed {
    // The index in RenderGraph::cv_lines() of the CV output each output is
    // assigned to, or none: unassigned, or an output the settings do not mark
    // (it is then not sent, CV-10).
    static constexpr std::ptrdiff_t no_line = -1;
    struct VoiceLines {
        std::ptrdiff_t pitch = no_line;
        std::ptrdiff_t gate = no_line;
        std::ptrdiff_t velocity = no_line;
        std::ptrdiff_t pressure = no_line;
        std::ptrdiff_t slide = no_line;
    };
    // What a voice puts out in the frames being rendered, as PitchGateVoice writes
    // it, and its places in RenderGraph::destinations_ (CV-17): three Sources and
    // a Destination, the semitones added to its pitch.
    struct Rendered {
        std::vector<double> pitch_volts;
        std::vector<double> pitch; // as a Source
        std::vector<double> gate;
        std::vector<double> velocity;
        std::vector<double> pressure;
        std::vector<double> slide;
        std::vector<NoteVoices::Place> played;
        // What the note's own modulation added when its voice was last its own, in
        // semitones: the pitch stays, and so does that (VOX-3).
        double kept = 0.0;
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
    // What puts its pitch in tune (TUN-8); without points, nothing does.
    std::vector<PitchTable> tables;
    std::vector<Rendered> rendered;
    // Each voice's held notes, gate and retrigger countdown: what this node is
    // doing, which the track's device in the next graph takes over. Not a plain
    // `playing`, because an edit can change how many voices there are.
    PitchGateVoices voices;

    // Of the Layers it is in, those that a Layer Selector may keep from playing (STK-22),
    // the outermost first. In a Layer its notes wait here until the frames are rendered that
    // they are in, and the selectors have their values for those, which feed() is called for:
    // then those let in go to the voices.
    std::vector<LayerChoice> choices;
    NoteTape waiting;
    struct Part {
        DestinationValues* values = nullptr;
        std::size_t first = 0;
        std::size_t frames = 0;
        double seconds_per_frame = 0.0;
    };
    // What there is to render, until it is.
    std::optional<Part> due;
    // What brings notes only then, for its track or a Layer it is in: these go first.
    std::vector<SourceFeed*> late;

    void render(const Part& part) noexcept EVENFLOW_REALTIME;
    void feed() noexcept EVENFLOW_REALTIME override;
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
    void render_reset(bool starts, std::size_t from, std::size_t count, double seconds_per_frame,
                      double* volts) noexcept EVENFLOW_REALTIME;
    // How many frames a pulse stays high when the pulse period is `period_frames`
    // long (CV-31): its width, at least one frame. render() cuts it short where
    // the next pulse comes first, so that the output is low in between.
    [[nodiscard]] std::uint32_t width_frames(double period_frames,
                                             double seconds_per_frame) const noexcept
        EVENFLOW_REALTIME;
};

// Where a track's sound goes (TRK-20): into the Group it is in, an Audio Track, Main, a hardware
// output of the device, known by its first channel, or nowhere: to its Sends only,
// or to a hardware output the device lacks (TRK-22).
struct WayOut {
    enum class To : std::uint8_t { main, track, hardware, nowhere };
    To to = To::main;
    TrackId track{};           // the Group or Audio Track, if it goes to one
    std::uint32_t channel = 0; // the hardware output's left channel, if it goes to one

    friend bool operator==(const WayOut&, const WayOut&) = default;
};

// What a track is doing: all that goes on across an edit (RT-2), apart from
// what its devices hold themselves.
struct TrackPlaying {
    // Its clips: which plays, which waits, and their sound or notes.
    TrackPlayer player;
    // A MIDI Track's previewed notes, and what sounds of these, of its clips'
    // and of its input's.
    NotePreviews previews;
    WaitingNotes waiting; // its clips' notes, while it is played live (LAT-8)
    TrackNotes notes;
    // With MIDI effects before its Instrument, `notes` are those they make, and these are what
    // goes into them.
    TrackNotes notes_in;
    bool with_effects = false;
    // A voice for each of those notes (VOX-1), which per-voice Sources go by.
    NoteVoices voices;
    // What it heard of the MIDI input ports in the last block.
    HeardMidi hearing;
    bool has_made_notes = false; // whether CV made notes for it then (TOOL-51)
    // Whether the notes a MIDI Track takes are recorded, as the recording was last told.
    bool notes_recorded = false;
    // Where the clip it plays from the Grid is, as was last told (GRID-76).
    struct PlaceTold {
        ClipId clip{};
        MidiPlayer::Anchor anchor{};
        double rate = 0.0;
        std::uint64_t frame = 0;
    };
    PlaceTold place_told;
    // Where its sound went until the last edit that gave it another output, and how
    // much of it has moved since: 0 to 1. Settled at any other time.
    WayOut former_output;
    GainRamp moved;
    // How much is heard of what an Audio Track takes in, by its monitor (TRK-25), and of
    // its clip, which is silent while the track only carries what is soloed (MIX-10).
    GainRamp input_share;
    GainRamp clip_share;
    // What it hears of the hardware input it takes (TRK-31), by its monitor and solo.
    HeardInput hardware;
    // Lets no more out of its chain while that is being emptied (SIG-6).
    ChainClearing clearing;
    // The level of what the track puts out, after its strip (MIX-5): the
    // audio thread measures it and publishes it after each block.
    LevelMeter meter;

    // What the UI sees, as of the last block: the level; the id of the clip
    // playing (0 for none; Project ids start at 1) and its progress; and the id of
    // the clip waiting to launch (0 for none).
    PublishedLevel level;
    Published<std::uint64_t> clip;
    Published<double> progress;
    Published<std::uint64_t> pending;
    // One more than the ticks left until that starts, until a stop that waits, and until its
    // Next Action is due, or 0 where there is none.
    Published<std::uint64_t> pending_left;
    Published<std::uint64_t> stop_left;
    Published<std::uint64_t> back_left;
    Published<bool> with_grid;
    Published<bool> idle; // no clip of it plays
    Published<std::uint64_t> next_left;
};

// A track's part of the block being rendered, each buffer at least as long as
// the longest block (RenderGraph::reserve_block()). Only the thread rendering
// the track writes it; the sum it goes into takes it from there (add_inputs()).
struct TrackBlock {
    // The track's sound before its strip.
    std::vector<double> out_left;
    std::vector<double> out_right;
    // Whether there may be any: if not, the buffers are not written.
    bool sounds = false;
    // The same before the delay that comes ahead of the strip, where Sends take it
    // (SendNode): the buffers above, or those below if there is such a delay.
    const double* tap_left = nullptr;
    const double* tap_right = nullptr;
    std::vector<double> early_left;
    std::vector<double> early_right;
    // The same before its effects, if anything takes it there (MixPlace::dry_taken).
    std::vector<double> dry_left;
    std::vector<double> dry_right;
    // Scratch: what an Audio Track takes in, while its monitor changes or is off.
    std::vector<double> in_left;
    std::vector<double> in_right;
    // While the track moves from one sum to another (TrackPlaying::moved): how much
    // of it has, for each frame.
    bool moving = false;
    std::vector<double> moved;
    // How long its gains take to change.
    std::size_t ramp_frames = 0;
    // Whether its sound for this block is rendered, and its sides filled: by the
    // first of its passes (RenderGraph::MixPass) or by RenderGraph::begin_chains().
    bool sound_ready = false;

    // How it stands to what is soloed (RenderGraph::follow_solo()): whether it is
    // itself, or is in a Group that is; whether it is so or on the way from there,
    // and all it puts out may be heard; and whether it is so or only on the way to
    // there, and takes in whatever comes.
    bool soloed = false;
    bool from_solo = false;
    bool to_solo = false;
    // Whether solo lets what it puts out go on to its Group or Main.
    bool output_open = true;
    // Whether a Device listens to it or to what it goes on to, and it is itself not heard
    // because of solo: what goes into it then goes on doing so (MIX-12).
    bool feeds_sidechain = false;
    // Whether solo lets an Audio Track's clip be heard, not only what it takes in.
    bool clip_open = true;
    // Whether its monitor lets what it takes in be heard (RenderGraph::follow_monitors()).
    bool input_heard = true;
    // Whether its Timeline's clips rest since it is recorded there (REC-15).
    bool clips_rest = false;
    // Whether the notes that come in on a MIDI Track are heard.
    bool hears_notes = false;
    // Where what other tracks bring it is to go too, before its monitor and by itself, if it
    // is recorded (TRK-39): null otherwise. As long as what is left of the device's block.
    std::array<float*, 2> brought{};
};

// What an Audio Track takes in, for a recording.
struct TakenIn {
    std::optional<InputChannels> hardware; // if the device has it
    bool tracks = false;
    std::size_t tracks_late = 0; // how late what they bring is
    bool main = false;           // Main itself, which is recorded alone (TRK-33)
};

// What a track's MIDI effects made of a block's notes. They keep them until the next one.
struct MadeNotes {
    std::span<const LiveMidiEvent> notes;
    bool anew = false; // NoteEffects::begins_anew(), before they did
};

struct TrackNode {
    TrackId id{};
    // What its notes are tuned by at a MIDI output (SCL-6): in RenderGraph::tunings_, or null.
    const Tuning* tuning = nullptr;
    std::optional<double> bend_range{};
    std::optional<MpeOutput> mpe_output{}; // of its MIDI output (MPE-9)
    TrackKind kind = TrackKind::audio;
    // The Group it is in, in the same graph: null if in none.
    TrackNode* group = nullptr;
    // Where its sound goes, and the track that is, if it is one: null otherwise.
    WayOut output;
    TrackNode* output_track = nullptr;
    // When what an Audio Track takes in is heard (TRK-34), and the hardware input that is,
    // if it takes one and the device has it (TRK-32).
    InputMonitor input_monitor = InputMonitor::on;
    bool takes_main = false; // TRK-33
    std::optional<InputChannels> hardware_input;
    // Set by the UI thread at any time (RenderGraph::set_armed()).
    std::atomic<bool> armed{false};
    // The same, by RenderGraph::set_cued(): whether the headphones hear it (CUE-2).
    std::atomic<bool> cued{false};
    std::vector<ClipNode> clips; // in its Slots
    TimelineRuns timeline;
    [[nodiscard]] TrackClips all_clips() const noexcept EVENFLOW_REALTIME
    {
        return {.grid = clips, .timeline = &timeline};
    }
    // Where a MIDI Track sends its notes (TRK-12), and the track whose Instrument that
    // is, if it is another's (TRK-26): null otherwise.
    MidiDestination midi_destination;
    TrackNode* notes_to = nullptr;
    // What a MIDI Track hears while its monitor is on, and when that is (TRK-10,
    // TRK-11): the input ports, or the notes of this other track, if not null (TRK-26).
    HeardMidi midi_input;
    TrackNode* notes_from = nullptr;
    InputMonitor midi_monitor = InputMonitor::automatic;
    // The notes it sends in a block, if any track takes them.
    NoteTape notes_sent;
    // Its own MIDI effects (MFX-1), and what goes into them. Whether what it takes from
    // `notes_from` is that (MFX-6).
    NoteEffects note_effects;
    NoteTape notes_before;
    bool takes_before = false;
    // This block's, where they were made before the tracks are dealt with in turn.
    std::optional<MadeNotes> made_ahead{};
    [[nodiscard]] std::span<const LiveMidiEvent> taken_notes() const noexcept EVENFLOW_REALTIME
    {
        return takes_before && !notes_from->note_effects.empty()
                   ? notes_from->notes_before.events()
                   : notes_from->notes_sent.events();
    }
    // Null where the notes are known as the block begins.
    std::unique_ptr<LateNotes> late_notes;
    // A MIDI Track's Instrument, or its Instrument Stack, then the effects (TRK-1). A
    // MIDI Track without either has none.
    Chain chain;
    // A MIDI Track's pitch and gate device, in place of an Instrument (CV-10): the track
    // then has no chain. Or those in the Layers of its Instrument Stack. Then the voices of
    // each.
    std::vector<std::unique_ptr<PitchGateNode>> pitch_gates;
    std::vector<TrackVoices> pitch_gate_voices;
    // The track's clock output devices (CV-30), on an Audio or a MIDI Track.
    std::vector<ClockNode> clocks;
    // The track's volume, pan and mute among the graph's DestinationValues (MIX-6).
    DestinationValues::Index volume = 0;
    DestinationValues::Index pan = 0;
    DestinationValues::Index mute = 0;
    // Set by the UI thread at any time (RenderGraph::set_mixer()).
    MixerSettings mixer;
    // Its Sends, in the order of the Returns: only those in use (SEND-7). Then what
    // Audio Tracks take in from it (TRK-23), and the Devices that listen to it (SIDE-1).
    std::vector<SendNode> sends;

    TrackPlaying playing;
    // What its volume, pan and mute, and solo, do to its sound.
    StripGains strip;
    TrackBlock block;
    MixPlace place;
    // How many frames late the sound is that it starts from: what it takes in (LAT-1).
    std::size_t input_latency = 0;
    // What is played on it is heard, as it was when this graph was made (LAT-8).
    bool live = false;
    // How late its sound is where it goes, but for its own delay.
    std::size_t output_latency = 0;
    // How much later than the others all it sends out leaves, in frames: earlier if
    // below 0 (TRK-30).
    std::int64_t own_delay = 0;
    // With a delay of its own, what its devices send to a CV line goes through a
    // lane of the track's before it adds to the line's (CV-6). What its notes make always does.
    struct CvLane {
        std::size_t line = 0; // the index in RenderGraph::cv_lines()
        bool of_notes = false; // from a pitch and gate device, whose notes may have waited
        // And one with an audio input: they leave at once, as much later is the sound (HWD-7).
        bool at_once = false;
        bool of_sound = false; // the track's, which goes nowhere else (REC-42)
        std::uint32_t channel = 0;
        std::vector<double> scratch;
        VoltageDelay delay;
    };
    std::vector<CvLane> cv_lanes;
    std::vector<std::size_t> sound_lines; // those that its sound goes to
    // After its chain: puts the sound into the lanes of those, if there are any.
    void send_sound_as_volts(std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Makes an Audio Track's clip as late as that.
    DelayLine<2> clip_delay;
    // Holds the track's sound back until it is as late as all that goes into the
    // same sum (LAT-1).
    DelayLine<2> delay;
    // What the headphones hear of it (CUE-2): its sound as it goes into the strip, held back for
    // as long as Main's way takes from there (CUE-4). Used only with a cue output.
    struct Cue {
        DelayLine<2> delay;
        GainRamp gain;
    };
    Cue cue;
    // Where the crossfader is in the strip's time, if it is on a side of it (XFD-1).
    std::optional<DestinationValues::Index> crossfader;
    // How late what comes out of its strip is.
    std::size_t strip_lateness = 0;
    // The tracks that a follower listening to it moves: they render after it, so that
    // what it measures reaches them in the same block (FOL-7).
    std::vector<TrackNode*> followed_by;
    // Its stage in this graph alone, for which the followers' wait points were worked
    // out (DestinationValues::schedule()).
    std::size_t own_stage = 0;
    // Whether other tracks go into it, in this graph alone. `place` is the audio thread's once
    // the graph plays; this stays, so any thread may ask.
    bool takes_tracks = false;

    // An edit took the Instrument away, or the track while its sound was held
    // back, so this graph, being replaced, fades the track out (RT-2).
    bool leaving = false;
    // The track goes on in a newer graph: here it is silent, unless it is `leaving`.
    bool gone_on = false;
    // A loop that got too loud was heard in it, and it is to forget that
    // (RenderGraph::forget_broken_loops()).
    bool heard_broken = false;

    // Whether it is that track, or in that Group, or in one that is.
    [[nodiscard]] bool is_or_is_in(TrackId track) const noexcept EVENFLOW_REALTIME
    {
        for (const TrackNode* node = this; node != nullptr; node = node->group) {
            if (node->id == track) {
                return true;
            }
        }
        return false;
    }

    // Audio thread: what its strip goes by, on a way that solo leaves open or not.
    [[nodiscard]] StripGains::Hearing hearing(bool open) const noexcept EVENFLOW_REALTIME
    {
        return {.let = open && !leaving,
                .ramp_frames = block.ramp_frames,
                .side = mixer.side.load(std::memory_order_relaxed),
                .curve = mixer.curve.load(std::memory_order_relaxed)};
    }
    // Audio thread: whether it has a sound to start from in this block: what it
    // takes in, or clips.
    [[nodiscard]] bool has_sound() const noexcept EVENFLOW_REALTIME;
    // Audio thread: whether its hardware input is to be heard. A track that is only on the
    // way from a soloed one brings neither that nor its clip, and one that has gone on in a
    // newer graph leaves it to that.
    [[nodiscard]] bool hears_hardware() const noexcept EVENFLOW_REALTIME
    {
        return block.input_heard && block.clip_open && !gone_on;
    }
    // Audio thread: whether a Send still holds some of its sound back.
    [[nodiscard]] bool sends_wait() const noexcept EVENFLOW_REALTIME
    {
        return std::any_of(sends.begin(), sends.end(), [](const SendNode& send) {
            return !send.delay.drained();
        });
    }
    // Audio thread: marks it as `heard_broken`, and all that its sound goes on to.
    void spread_broken() noexcept EVENFLOW_REALTIME;
    // Audio thread: its chain and its delays forget what they heard.
    void forget_sound() noexcept EVENFLOW_REALTIME;
    // Audio thread: sets out for what monitor and solo let of that be heard.
    void aim_shares() noexcept EVENFLOW_REALTIME;
    // Audio thread: puts that into its block.
    void render_sound(const MixBus& bus, std::size_t frames, std::size_t fade_frames,
                      const Pace& pace) noexcept EVENFLOW_REALTIME;
    // Audio thread: in place of that, while there is none.
    void skip_sound(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;

    // Audio thread, after each block: publishes which clips play and wait.
    void publish_clips() noexcept EVENFLOW_REALTIME;

    // Audio thread: goes on from where the same track is in the graph being
    // replaced, and fades out the clips no longer on it. `old` keeps only what
    // it has to fade out itself: an Instrument that is gone.
    void take_over_from(TrackNode& old, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Only its clips' player, and its plugins.
    void begin_anew_from(TrackNode& old, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
};

// What a Scene launch does to one track: launches the clip at index `clip`
// in the track's list, or stops the track.
struct SceneEntry {
    static constexpr std::size_t stop = static_cast<std::size_t>(-1);
    // Nothing: an empty Slot without its stop mark (GRID-40).
    static constexpr std::size_t play_on = stop - 1;
    std::size_t track = 0; // index in the graph's tracks
    std::size_t clip = stop;
};

struct SceneNode {
    SceneId id{};
    // Those it sets as it starts (GRID-45).
    std::optional<Tempo> tempo{};
    std::optional<TimeSignature> time_signature{};
    std::vector<SceneEntry> entries;
    NextActionNode next{};
    // When its longest clip has played through as often as `next` says (NEXT-11).
    PlayLength through{};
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
    std::string name{};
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
    std::size_t ahead = 0; // in frames, of Main's sound: it is in an Outboard (LAT-10)
    // Makes the voltages of the pitch and gate and clock devices as late as the
    // tracks (CV-6). Prepared only where one of them sends.
    VoltageDelay delay;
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
        Published<float> dynamic_sample; // the last one of a dynamic line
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
    // The voltage at the output now, for the UI: what sample_for() asked for, with what
    // the calibration takes away put back.
    [[nodiscard]] double volts_now() const noexcept
    {
        const float now = dynamic ? playing.dynamic_sample.read() : sample;
        return static_cast<double>(now) * span_volts * calibration.gain + calibration.offset_volts;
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
    std::int64_t track_delay = 0; // its track's own delay (TRK-30)
};

// Main in a graph (MIX-7): what the tracks in no Group, the Groups and the Returns add
// up to goes through its chain, then its volume. Only the graph in play has its Main
// in use, on what all the graphs add to the sum, so what an edit removed fades out
// through it.
struct MainNode {
    MixPlace place;
    // How many frames late the sum is that goes into the chain (LAT-1).
    std::size_t input_latency = 0;
    Chain chain;
    // As a track's (SIG-6).
    ChainClearing clearing;
    // After the chain: makes up for what its plugins that are skipped report (TRK-3),
    // so switching one moves nothing.
    DelayLine<2> delay;
    // Its volume as a linear gain, which the UI thread sets at any time
    // (RenderGraph::set_mixer()); it is the Base Value of the Destination.
    std::atomic<double> gain{1.0};
    DestinationValues::Index volume = 0; // MIX-14
    std::atomic<double> crossfade{0.0};  // the same of the crossfader (XFD-1)
    DestinationValues::Index crossfader = 0;
    std::atomic<double> groove{1.0}; // the same of the amount of groove (GRV-4)
    DestinationValues::Index groove_amount = 0;
};

// A hardware output of the device that tracks go to (TRK-20), and the sum of what
// goes there in the block, at least as long as the longest block. Like Main's, only
// the graph in play has it in use.
struct HardwareNode {
    std::uint32_t left = 0;
    std::optional<std::uint32_t> right;
    std::size_t ahead = 0; // in frames, of Main's sound: it is in an Outboard (LAT-10)
    MixPlace place;
    std::vector<double> sum_left;
    std::vector<double> sum_right;
};

// A control that moves a parameter (MAP-1), on a port that is there and has Remote on.
struct ControllerNode {
    ControllerMapping mapping{};
    DestinationValues::Index place = 0; // of its Destination, in its own graph
    std::size_t port = 0;
    DestinationRange range{};
    double from = 0.0; // the travel at its ends
    double to = 1.0;
    // Where it was last put, by which of all the moves; 0 if by none.
    double value = 0.0;
    std::uint64_t number = 0;
    bool layered = false; // something else drove the parameter then
    ControlReader reader{};
    PickUp pick_up{};
    std::optional<double> waits_at{}; // where the control stands, in the units of `value`
    // What the UI thread knows.
    bool told = true;
    bool wait_told = true;
    // Where the control last said that it is, and for how many seconds it has said nothing.
    std::optional<double> heard{};
    double quiet = 0.0;
    bool busy = true; // one of RenderGraph::busy_controllers()

    // What it has gone through, for the same control in the next graph.
    void take_over_from(const ControllerNode& old) noexcept EVENFLOW_REALTIME
    {
        value = old.value;
        number = old.number;
        layered = old.layered;
        told = old.told;
        if (mapping.control == old.mapping.control && mapping.port == old.mapping.port) {
            reader = old.reader;
            heard = old.heard;
            quiet = old.quiet;
            if (from == old.from && to == old.to) {
                pick_up = old.pick_up;
                waits_at = old.waits_at;
                wait_told = old.wait_told;
            }
        }
    }
};

// A button that triggers a command, on a port that is there and has Remote on.
struct TriggerNode {
    ControlTrigger trigger{};
    std::size_t port = 0;
    bool down = false;
};

// Pads that launch, on a port that is there and has Remote on.
struct PadNode {
    struct Target {
        enum class Kind : std::uint8_t { none, empty, clip, group };
        Kind kind = Kind::none;
        TrackId track{};
        ClipId clip{};
    };
    PadMapping mapping{};
    std::size_t port = 0;
    std::vector<SceneId> scenes;
    // Of every Scene, those of as many tracks as the block has across; none for Scenes.
    std::vector<Target> targets;
    // For each pad that is down, the clip it holds, wherever the block is by then.
    struct Held {
        TrackId track{};
        ClipId clip{};
    };
    std::vector<std::optional<Held>> held;
};

// For the UI thread: where the parameter of a control is between the ends that it has for that,
// from 0 to 1, and what the control last said; below 0 if that is not known.
struct ControllerPlace {
    std::atomic<double> stands{-1.0};
    std::atomic<double> heard{-1.0};
    std::atomic<bool> moves{false}; // the control does, or did just now
};

class RenderGraph {
public:
    // Audio thread: whether the voices wait for sound from the disk (AudioFormat).
    void set_waits_for_disk(bool waits) noexcept EVENFLOW_REALTIME
    {
        for (TrackNode& track : tracks_) {
            track.playing.player.set_waits_for_disk(waits);
        }
    }

    [[nodiscard]] std::span<TrackNode> tracks() noexcept { return tracks_; }
    // The Project's amount of groove (GRV-4) as it was at the end of what was rendered last.
    [[nodiscard]] double groove_amount() const noexcept EVENFLOW_REALTIME
    {
        // Before the first block there is no last value.
        return destinations_.unmodulated(main_.groove_amount)
                   ? main_.groove.load(std::memory_order_relaxed)
                   : destinations_.last(main_.groove_amount);
    }
    // Audio thread: its routes are made, and lead to no other graph (mix_routes.hpp).
    bool routed_alone = false;
    [[nodiscard]] MainNode& main() noexcept EVENFLOW_REALTIME { return main_; }
    // One for each hardware output, in the order they were given.
    [[nodiscard]] std::span<HardwareNode> hardware() noexcept EVENFLOW_REALTIME
    {
        return hardware_;
    }
    // The one whose left channel this is; null if none is.
    [[nodiscard]] HardwareNode* find_hardware(std::uint32_t left) noexcept EVENFLOW_REALTIME;
    // Audio thread, once all its tracks are rendered: sums what goes to each hardware
    // output, after each one's strip, for `frames` frames.
    void sum_hardware(std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Audio thread: adds those sums to the device's outputs from frame `first` on,
    // after what is there (TRK-21).
    void add_hardware(std::span<float* const> outputs, std::size_t first,
                      std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Audio thread, as add_hardware(): adds what the track sends on, after its strip, or
    // what goes into that.
    void add_track(TrackId track, float* left, float* right, std::size_t frames,
                   bool before_strip = false) const noexcept EVENFLOW_REALTIME;
    // How late that is where it goes, but for the track's own delay (TRK-30).
    [[nodiscard]] std::size_t output_latency(TrackId track) const noexcept;
    // What the sound of one that is played live waits for (LAT-8). UI thread.
    [[nodiscard]] std::vector<HeldBack> held_back(const TrackNode& live) const;
    // One for each CV output, in the order the outputs were given (CV-1).
    [[nodiscard]] std::span<CvLine> cv_lines() noexcept { return cv_lines_; }
    [[nodiscard]] std::span<const CvLine> cv_lines() const noexcept { return cv_lines_; }
    // The CV level devices that send to one of them.
    [[nodiscard]] std::span<const CvLevelNode> cv_levels() const noexcept { return cv_levels_; }
    // Whether the MIDI output port at this index sends clock (SYNC-1).
    [[nodiscard]] bool sends_clock(std::size_t port) const noexcept EVENFLOW_REALTIME
    {
        return port < midi_outputs_.size() && midi_outputs_[port].sends_clock;
    }
    // How many frames after the engine makes them the messages of the MIDI output
    // port at this index leave: as late as the audio, and its offset (SYNC-3).
    [[nodiscard]] std::size_t midi_output_delay(std::size_t port) const noexcept EVENFLOW_REALTIME
    {
        return port < midi_outputs_.size() ? midi_outputs_[port].delay : latency_;
    }
    // How many more frames than midi_output_delay() the notes of each track with a
    // delay of its own wait, by MidiEvent::source (TRK-30).
    [[nodiscard]] std::span<const MidiSourceDelay> midi_source_delays() const noexcept
        EVENFLOW_REALTIME
    {
        return midi_source_delays_;
    }
    // How many frames later than they arrive the messages of the MIDI input port
    // at this index count (SYNC-3).
    [[nodiscard]] std::size_t midi_input_delay(std::size_t port) const noexcept EVENFLOW_REALTIME
    {
        return port < midi_input_delays_.size() ? midi_input_delays_[port] : 0;
    }
    // Whether it is set to MPE (MPE-1).
    [[nodiscard]] bool midi_input_mpe(std::size_t port) const noexcept EVENFLOW_REALTIME
    {
        return port < midi_inputs_mpe_.size() && midi_inputs_mpe_[port] != 0;
    }
    // How many frames earlier its messages count when they are recorded, where the user set
    // that (SYNC-3): played live they cannot be.
    [[nodiscard]] std::int64_t midi_input_early(std::size_t port) const noexcept EVENFLOW_REALTIME
    {
        return port < midi_inputs_early_.size() ? midi_inputs_early_[port] : 0;
    }
    // Before it plays: the transport follows the modular (SYNC-17), whatever the ports say.
    // Another number tells of another clock.
    void follow_modular(const CvClockInputs& inputs, std::uint64_t number);
    // Before reserve_block(): these go to the Scope while this graph plays (TOOL-61).
    void watch(const ScopeSignals& signals, std::uint32_t number, std::shared_ptr<ScopeFeed> feed);
    // Last of all, once the CV has been rendered: sends them, for those frames.
    void feed_scope(std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Before reserve_block(): what is recorded (REC-40).
    void tape(std::vector<std::shared_ptr<VoltageTape>> tapes);
    [[nodiscard]] bool has_tapes() const noexcept EVENFLOW_REALTIME { return !tapes_.empty(); }
    // With feed_scope(), for the frames of the device from `frame` on.
    void feed_tapes(std::int64_t frame) noexcept EVENFLOW_REALTIME;
    // After feed_scope(): what that one is told of, in the frames of the last run, as a sound
    // (REC-42): CvLevelDevice::sound_volts, or all of a control's travel, at full scale. Nothing
    // is changed where it is not there.
    void read_tape(const VoltageTape& tape, std::span<float> sound) const noexcept
        EVENFLOW_REALTIME;
    // How many frames that is behind the song.
    [[nodiscard]] std::size_t lateness_of(const VoltageTape& tape) const noexcept;
    // How much earlier than it is heard a sound comes in from an Outboard, for what Main takes
    // (LAT-10).
    [[nodiscard]] std::size_t main_takes() const noexcept { return main_.chain.latency().reported; }
    [[nodiscard]] const ClockSource& clock_source() const noexcept EVENFLOW_REALTIME
    {
        return clock_source_;
    }
    // The modular's, if that is the source.
    [[nodiscard]] const CvClockInputs* cv_clock() const noexcept EVENFLOW_REALTIME
    {
        return cv_clock_ ? &*cv_clock_ : nullptr;
    }
    // How many frames later than they arrive its messages count, or with a minus
    // earlier (SYNC-3).
    [[nodiscard]] std::int64_t clock_offset() const noexcept EVENFLOW_REALTIME
    {
        return clock_offset_;
    }
    // What a stop or a Scene waits for (GRID-3).
    [[nodiscard]] const LaunchQuantization& launch_quantization() const noexcept EVENFLOW_REALTIME
    {
        return project_quantization_;
    }
    // Null if there is no such Scene.
    // The loop range, on or off, for Punch (REC-21).
    [[nodiscard]] const LoopRange& range() const noexcept { return range_; }
    // The same, if it is on.
    [[nodiscard]] const std::optional<LoopRange>& loop() const noexcept { return loop_; }
    // The first place that ends playing (TLN-17) after `from`; none if there is none.
    [[nodiscard]] std::optional<Tick> next_stop(Tick from) const noexcept EVENFLOW_REALTIME
    {
        const auto next = std::ranges::upper_bound(stops_, from);
        return next == stops_.end() ? std::nullopt : std::optional(*next);
    }
    // The song's tempos and time signatures (TMP-1, TMP-8).
    [[nodiscard]] const TempoMap& song() const noexcept { return song_; }
    [[nodiscard]] std::span<const SceneNode> scenes() const noexcept EVENFLOW_REALTIME
    {
        return scenes_;
    }
    // Tells every track what the Scene playing leads to at `tick` by itself: `scene` plays,
    // or without one all stop.
    void come(const SceneNode* scene, Tick tick) noexcept EVENFLOW_REALTIME;
    // Audio thread, before a block: what the user asks for at tick `asked`, the
    // block's first. It takes effect on the next boundary from there of its
    // launch quantization, or at once without any (TR-12). Without `asked` the
    // transport is stopped, and it waits for that to play (TR-3). Nothing happens
    // for an id the graph does not have.
    // Launches the recordings into Slots that have not been yet, once the transport runs or
    // is about to (GRID-72).
    void begin_recordings(std::optional<Tick> asked, bool runs) noexcept EVENFLOW_REALTIME;
    // Those of the group end on their next boundary.
    void end_recordings(std::uint32_t group, std::optional<Tick> asked) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] bool recording_waits() const noexcept EVENFLOW_REALTIME;
    void launch_clip(TrackId track, ClipId clip, std::optional<Tick> asked) noexcept
        EVENFLOW_REALTIME;
    // The clip from `place` in it (GRID-51), with the Project's launch quantization; see
    // TrackPlayer::launch_from().
    void launch_clip_from(TrackId track, ClipId clip, double place,
                          std::optional<Tick> asked) noexcept EVENFLOW_REALTIME;
    // Moves what plays on the track, or those in a Group, `steps` steps of the Project's launch
    // quantization on, or back with a minus (GRID-50).
    void nudge(TrackId track, int steps) noexcept EVENFLOW_REALTIME;
    // Drops the launch or stop that waits (GRID-41): on every track, on one or those in a
    // Group, or where it is what launching the Scene asked for.
    void cancel(std::optional<TrackId> track) noexcept EVENFLOW_REALTIME;
    void cancel_scene(SceneId scene) noexcept EVENFLOW_REALTIME;
    // Stops every track, with the Project's launch quantization (GRID-42).
    // Back to the Timeline, for a Track, those in a Group, or all (GRID-63).
    void go_back(std::optional<TrackId> track, std::optional<Tick> asked) noexcept
        EVENFLOW_REALTIME;
    // While the transport is stopped: the same at once, or with `grid` to the Grid.
    void change_to(std::optional<TrackId> track, bool grid) noexcept EVENFLOW_REALTIME;
    void stop_all(std::optional<Tick> asked) noexcept EVENFLOW_REALTIME;
    // The clip's own launch control goes down or up (GRID-30), as launch_clip().
    void press_clip(TrackId track, ClipId clip, bool down, std::optional<Tick> asked,
                    double velocity = 1.0) noexcept EVENFLOW_REALTIME;
    // With the Project's launch quantization (GRID-3). A Group's tracks too
    // (GRP-6).
    void stop_track(TrackId track, std::optional<Tick> asked) noexcept EVENFLOW_REALTIME;
    // As one action (GRID-10, GRID-11): every launch and stop waits for the same
    // boundary, with the Project's launch quantization.
    void launch_scene(SceneId scene, std::optional<Tick> asked, double velocity = 1.0) noexcept
        EVENFLOW_REALTIME;
    // Only of the tracks in this Group (GRP-6).
    void launch_group(TrackId group, SceneId scene, std::optional<Tick> asked,
                      double velocity = 1.0) noexcept EVENFLOW_REALTIME;
    // Copies the mixer's settings from `project` to this graph's tracks, found
    // by id, and to Main. UI thread, any time, even while the graph plays: it
    // only stores to atomics. A track the graph does not have is skipped (it
    // needs a new graph first, see Engine::update()).
    void set_mixer(const Project& project) noexcept;
    // The tracks that are armed (TRK-37): no others are. UI thread, any time, as
    // set_mixer().
    void set_armed(std::span<const TrackId> armed) noexcept;
    // The same for the tracks that the headphones hear (CUE-2).
    void set_cued(std::span<const TrackId> cued) noexcept;
    // UI thread.
    [[nodiscard]] TakenIn taken_in(TrackId track) const noexcept;
    // Whether it holds every Send of `project` that is turned up (SEND-7). UI thread.
    [[nodiscard]] bool has_sides_of(const Project& project) const noexcept; // XFD-1
    [[nodiscard]] bool has_sends_of(const Project& project) const noexcept;
    // Audio thread, first of these: finds out which tracks hear what they take in (TRK-34).
    void follow_monitors() noexcept EVENFLOW_REALTIME;
    // Audio thread, before the first stage of a block: looks up which tracks are
    // soloed (MIX-4), and returns whether any is.
    [[nodiscard]] bool read_solo() noexcept EVENFLOW_REALTIME;
    // Audio thread, after that: finds out which ways through the mix stay open, from
    // each track to what it goes into and to the Returns it sends to (MIX-10).
    // `any_solo` is the answer for the graph in play; without it, all do.
    // Gains change over `ramp_frames` frames in this block, those of a track that leaves
    // over `fade_frames`.
    void follow_solo(bool any_solo, std::size_t fade_frames,
                     std::size_t ramp_frames) noexcept EVENFLOW_REALTIME;
    // After a block: what its tracks' clips left to do before the next, as
    // TrackPlayer::steps_left().
    std::size_t steps_left(std::span<Stretcher*> into) const noexcept EVENFLOW_REALTIME;

    // Whether what this Device listens to comes a block late, as it closes a loop
    // (SIDE-5). UI thread.
    [[nodiscard]] bool sidechain_is_late(DeviceId device) const noexcept;
    // Audio thread, before a block: the Device whose sidechain is heard in place of its
    // output (SIDE-4), or none.
    void listen_to(DeviceId device) noexcept EVENFLOW_REALTIME { listened_ = device; }
    // Audio thread, before a block: the band of a parametric EQ heard by itself
    // (PEQ-8), or none. Told to every effect, so one that a new graph took over
    // from the old one hears the same.
    void listen_to_band(DeviceId device, std::optional<std::size_t> band) noexcept
        EVENFLOW_REALTIME;

    // UI thread, while the graph is not played or before it is handed over:
    // makes room in every track for blocks of up to `frames` frames, and gives the
    // loops of Sends their delay: `device_frames`, the longest block of the device,
    // which may be rendered in several (LAT-5). Allocates.
    void reserve_block(std::size_t frames, std::size_t device_frames);

    // Audio thread, once every track of the next `frames` frames has rendered: adds what is
    // cued, in time with Main (CUE-4). Nothing without a cue output.
    void add_cued(double* left, double* right, std::size_t frames, std::size_t fade_frames,
                  std::size_t ramp_frames) noexcept EVENFLOW_REALTIME;

    // UI thread, while the graph is not played: silences what its delay lines
    // hold.
    void clear_delays() noexcept;
    // How late the graph's sound is at its outputs, in frames: what the chain
    // with the most latency reports, and what Main's does (LAT-1).
    [[nodiscard]] std::size_t latency() const noexcept EVENFLOW_REALTIME { return latency_; }
    // Audio thread, once for each `frames` frames: makes the metronome's click
    // as late as Main (LAT-1).
    void delay_click(double* click, std::size_t frames, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;

    // What the faders, settings and Macros are at, for the modulation to lie on.
    void set_bases() noexcept EVENFLOW_REALTIME;
    // Audio thread, before anything else of the next `frames` frames: runs the
    // modulation and works out every Destination's value for them (MOD-13), which
    // the functions below then read. They are those of the device block from frame
    // `first` on, after render_midi(): every pitch and gate device's voices are
    // rendered for them, whether or not their outputs go anywhere.
    // `seconds_per_frame` turns the retrigger gap into frames, too. The synced LFOs
    // are where `transport`, which is for the whole device block, is (LFO-7). `inputs` is what
    // came with those frames.
    void run_modulation(const TransportBlock& transport, std::size_t first, std::size_t frames,
                        double seconds_per_frame, std::size_t ramp_frames,
                        const DeviceInputs& inputs = {}) noexcept EVENFLOW_REALTIME;
    // Audio thread: what the plugins are told of the transport in the frames rendered next,
    // the first of which is `ago` before the end of it.
    // And what came in on the device with those frames.
    void tell_transport(const RecentTransport& transport, std::int64_t ago,
                        const DeviceInputs& inputs) noexcept EVENFLOW_REALTIME
    {
        recent_transport_ = &transport;
        ago_ = ago;
        device_inputs_ = inputs;
    }
    // Audio thread, once all of a device block is rendered, for the graph that plays: what its
    // Hardware Instruments send goes to the ports (HWD-1).
    void send_hardware(std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME;
    // Audio thread, before run_modulation(): starts a free-running LFO's cycle
    // again (LFO-8).
    void retrigger(ModulatorId modulator, bool held) noexcept EVENFLOW_REALTIME
    {
        destinations_.retrigger(modulator, held);
    }
    // The same for a control taken over from its Range mapping by hand, and given back
    // (MOD-24, MOD-25); also before the graph is handed over.
    void take_over(const ModulationDestination& destination,
                   double setting) noexcept EVENFLOW_REALTIME
    {
        destinations_.take_over(destination, setting);
    }
    void release(const ModulationDestination& destination,
                 std::size_t glide_frames) noexcept EVENFLOW_REALTIME
    {
        destinations_.release(destination, glide_frames);
    }
    // Audio thread: by a controller (MAP-5), `after` frames into the block.
    void take_over_at(DestinationValues::Index destination, double travel,
                      std::size_t after) noexcept EVENFLOW_REALTIME
    {
        destinations_.take_over_at(destination, travel, after);
    }
    [[nodiscard]] DestinationValues::Index
    place_of(const ModulationDestination& destination) const noexcept EVENFLOW_REALTIME
    {
        return destinations_.place_of(destination);
    }
    [[nodiscard]] std::optional<double> stands_at(DestinationValues::Index destination)
        const noexcept EVENFLOW_REALTIME
    {
        return destinations_.stands_at(destination);
    }
    [[nodiscard]] bool layered(DestinationValues::Index destination) const noexcept
        EVENFLOW_REALTIME
    {
        return destinations_.layered(destination);
    }
    [[nodiscard]] std::span<TriggerNode> triggers() noexcept EVENFLOW_REALTIME
    {
        return triggers_;
    }
    // One for each of controllers(), in their order.
    // The number of the last move of any control to the Destination at `place`, which one of
    // them moves.
    void keep_move(DestinationValues::Index place, std::uint64_t number) noexcept
        EVENFLOW_REALTIME
    {
        last_moves_[place] = std::max(last_moves_[place], number);
    }
    [[nodiscard]] std::uint64_t last_move(const ModulationDestination& destination) const noexcept
        EVENFLOW_REALTIME
    {
        const DestinationValues::Index place = destinations_.place_of(destination);
        return place < last_moves_.size() ? last_moves_[place] : 0;
    }
    // Those of them that said something lately or have something to tell, by their places. Of a
    // thousand controls few are, and a block looks at no more than these. They are all busy at
    // first. There is room for each once.
    [[nodiscard]] std::vector<std::size_t>& busy_controllers() noexcept EVENFLOW_REALTIME
    {
        return busy_controllers_;
    }
    // The one of the calm ones to look at next.
    [[nodiscard]] std::size_t& next_calm_controller() noexcept EVENFLOW_REALTIME
    {
        return next_calm_controller_;
    }
    [[nodiscard]] std::span<ControllerPlace> controller_places() noexcept EVENFLOW_REALTIME
    {
        return controller_places_;
    }
    [[nodiscard]] std::span<PadNode> pads() noexcept EVENFLOW_REALTIME { return pads_; }
    [[nodiscard]] std::span<ControllerNode> controllers() noexcept EVENFLOW_REALTIME
    {
        return controllers_;
    }
    // Places in controllers(), in their order, of those that this message can be for.
    [[nodiscard]] std::span<const std::size_t>
    controllers_hearing(const MidiMessage& message) const noexcept EVENFLOW_REALTIME
    {
        return controllers_by_number_[message.data1 % controllers_by_number_.size()];
    }
    // Any thread: its Base Value, in its own units, as its Range mapping or a hand sets it.
    [[nodiscard]] std::optional<double>
    base_setting(const ModulationDestination& destination) const noexcept
    {
        return destinations_.base_setting(destination);
    }
    // Any thread: a Destination's value at the last frame run, as it is
    // rendered (a volume as a gain), or nothing while no modulation moves it
    // (MOD-6).
    [[nodiscard]] std::optional<double>
    modulated(const ModulationDestination& destination) const noexcept
    {
        return destinations_.modulated(destination);
    }

    // How late an Amount is (FOL-7).
    [[nodiscard]] std::optional<ModulationLateness>
    amount_lateness(AmountId amount) const noexcept
    {
        return destinations_.lateness_of(amount);
    }

    // The same in its own units, as the document has them (a volume in dB).
    [[nodiscard]] std::optional<double>
    modulated_setting(const ModulationDestination& destination) const noexcept
    {
        return destinations_.modulated_setting(destination);
    }
    [[nodiscard]] std::optional<double> modulator_output(ModulatorId modulator) const noexcept
    {
        return destinations_.output_of(modulator);
    }
    [[nodiscard]] std::optional<double> output_volts(const ModuleOutput& output) const noexcept
    {
        return destinations_.volts_of(output);
    }
    [[nodiscard]] std::optional<std::size_t> gate_step(ModulatorId module,
                                                       std::size_t row) const noexcept
    {
        return destinations_.step_of(module, row);
    }
    [[nodiscard]] std::vector<double> voice_outputs(ModulatorId modulator) const
    {
        std::vector<double> outputs(NoteVoices::count);
        outputs.resize(destinations_.voice_outputs_of(
            modulator, std::span<double, NoteVoices::count>(outputs.data(), NoteVoices::count)));
        return outputs;
    }

    // What an effect of Evenflow's own published for its panel since the last
    // call, if the graph has it and it has a reading.
    [[nodiscard]] std::optional<EffectReading> effect_readings(DeviceId device) noexcept;
    [[nodiscard]] GearLevels gear_levels(DeviceId device) noexcept;
    // What the effect with that id lets its panel read of its sound (PEQ-7), as
    // Engine::midi_effect_notes(). UI thread.
    [[nodiscard]] std::optional<MidiEffectNotes> midi_effect_notes(DeviceId device) noexcept;
    // Engine::effect_sound(). UI thread.
    [[nodiscard]] std::optional<EffectSound> effect_sound(DeviceId device, EffectSignal where,
                                                          std::span<float> into) noexcept;

    // Audio thread: renders the `frames` frames of the device block from frame
    // `first` on of every track of `stage`, in parallel on `bus.pool` (none: on this
    // thread), and works out what its strip's volume, pan, mute and solo make of
    // them. What they go into adds them after that (add_inputs()); nothing is
    // limited (SIG-2). Gains change over the frames follow_solo() got. Each track's level,
    // as it adds to the sum, is measured and published (MIX-5). `frames` is at
    // most what reserve_block() made room for.
    // A track renders in three passes, at the end of each of which a follower may
    // listen to it (FOL-1): its sound, with what its Devices listen to; its chain;
    // then its delay, strip and meter.
    enum class MixPass : std::uint8_t { sound, chain, out };
    // Audio thread: the passes `from` to `to` of the tracks of `stage`.
    void mix_tracks(std::size_t stage, const MixBus& bus, std::size_t first, std::size_t frames,
                    std::size_t fade_frames, const Pace& pace,
                    MixPass from = MixPass::sound, MixPass to = MixPass::out) noexcept
        EVENFLOW_REALTIME;
    // Audio thread: whether a follower listens to a track of `stage` between its
    // passes, so that they are to be rendered one at a time.
    [[nodiscard]] bool splits(std::size_t stage) const noexcept EVENFLOW_REALTIME
    {
        return stage < splits_.size() && splits_[stage];
    }
    // Audio thread: after the pass `done` of the tracks of `stage`, gives the followers
    // what they listen to there, and works out what waited for it.
    void reach(std::size_t stage, MixPass done) noexcept EVENFLOW_REALTIME;
    // Audio thread: the same for Main, whose sound `left` and `right` are, once it is
    // summed (MixPass::sound) and through its chain (MixPass::chain).
    void reach_main(MixPass done, const double* left, const double* right) noexcept
        EVENFLOW_REALTIME;
    // Audio thread: after Main's volume, what it puts out, or null if this graph's
    // Main is not heard; then all of the modulation still to be worked out.
    void finish_modulation(const double* left, const double* right) noexcept EVENFLOW_REALTIME;
    // Audio thread, once the routes are made: whether the tracks render in the stages
    // the followers' wait points were worked out for. If not, the followers measure
    // what they heard in the block before.
    void check_stages() noexcept EVENFLOW_REALTIME;
    // Audio thread, once every stage has rendered: takes what goes round each loop of
    // Sends, for a block to come (SEND-6). Returns whether one got too loud (SIG-5). All
    // that its sound went into is then to forget it: for that, once every graph has
    // closed its loops, follow_broken_loops() in each, and then forget_broken_loops().
    [[nodiscard]] bool close_loops(std::size_t frames, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    void follow_broken_loops() noexcept EVENFLOW_REALTIME;
    void forget_broken_loops() noexcept EVENFLOW_REALTIME;
    // Audio thread, between two blocks: empties every chain, delay and loop, plugins
    // included, so that nothing that sounded is heard again (TR-14).
    void forget_all_sound() noexcept EVENFLOW_REALTIME;
    // Audio thread, before a block: starts to clear the sound of a track, or of Main
    // (SIG-6). Then after each block, for all that are being cleared.
    // With a `device`, only that one of its chain is emptied.
    void clear_sound(TrackId track, std::optional<DeviceId> device,
                     std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    void go_on_clearing(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Audio thread, before mix_tracks() for the same frames: begins the chain of each
    // track of `stage` that needs rounds (Chain::needs_rounds()), with the track's
    // sound, in parallel on `bus.pool` (RT-3). Returns whether there is any. Their
    // rounds are then for the caller, and mix_tracks() finishes them. The clips play
    // on whatever becomes of their sound, so the track is where it should be when
    // its chain plays again.
    bool begin_chains(std::size_t stage, const MixBus& bus, std::size_t first,
                      std::size_t frames, std::size_t fade_frames,
                      const Pace& pace) noexcept EVENFLOW_REALTIME;
    // Audio thread: calls `body` with the chain of every track of `stage`.
    template <typename Body>
    void for_each_chain(std::size_t stage, Body& body) noexcept EVENFLOW_REALTIME
    {
        for (TrackNode& track : tracks_) {
            if (track.place.stage == stage) {
                body(track.chain);
            }
        }
    }
    // Audio thread, before Main's chain begins on those frames: Chain::let_rest(), which
    // begin_chains() calls for the tracks'.
    void let_main_rest(std::size_t first, std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        main_.chain.let_rest(destinations_, first, frames);
    }
    // Audio thread: what a chain of this graph plays in the frames that
    // run_modulation() was last called for, from `left` and `right`.
    [[nodiscard]] ChainBlock chain_block(double* left, double* right, std::size_t first,
                                         std::size_t frames,
                                         std::size_t fade_frames) const noexcept EVENFLOW_REALTIME
    {
        return {.left = left,
                .right = right,
                .dry_left = nullptr,
                .dry_right = nullptr,
                .first = first,
                .frames = frames,
                .fade_frames = fade_frames,
                .values = &destinations_,
                .time = modulation_time_,
                .transport = recent_transport_,
                .ago = ago_,
                .listened = listened_,
                .inputs = device_inputs_};
    }
    // The same of one of its tracks, from what that started with.
    [[nodiscard]] ChainBlock chain_block(TrackNode& track, std::size_t first, std::size_t frames,
                                         std::size_t fade_frames) const noexcept EVENFLOW_REALTIME
    {
        TrackBlock& own = track.block;
        ChainBlock block =
            chain_block(own.out_left.data(), own.out_right.data(), first, frames, fade_frames);
        if (track.place.dry_taken) {
            block.dry_left = own.dry_left.data();
            block.dry_right = own.dry_right.data();
        }
        return block;
    }

    // Audio thread, once a device block, for every graph in play before the first
    // render_midi(): its Instruments have no notes of this block yet.
    void begin_midi() noexcept EVENFLOW_REALTIME;
    // Audio thread: the notes of each of its plugin Instruments. Those of the newest
    // graph are where notes go: an Instrument on its way out in an older one fades
    // with its notes held, as ending them would cut off one that has no release.
    [[nodiscard]] std::span<const TrackInstrument> instruments() const noexcept EVENFLOW_REALTIME
    {
        return instruments_;
    }

    // Audio thread, once a device block: plays the MIDI Tracks' notes of the
    // ticks of `block` into `ports` (SYNC-6), or to one of `instruments` (PLG-24),
    // with those of `live`, what came in, that each track hears while `selected` is
    // the selected track (MID-40). A stopped transport ends the clips' notes. Those of a track
    // with TrackNode::late_notes come in the first run_modulation() after it. What this is given
    // stays until the block is rendered. What MIDI effects make of the notes is worked out on
    // `pool`, if there is one.
    void render_midi(const TransportBlock& block, std::span<const LiveMidiEvent> live,
                     TrackId selected, std::span<MidiBuffer* const> ports,
                     std::span<const TrackInstrument> instruments,
                     WorkerPool* pool) noexcept EVENFLOW_REALTIME;

    // For LateNotes::feed(): deals them, and tells the modulation.
    void deal_late(LateNotes& notes) noexcept EVENFLOW_REALTIME;

    // For HeardNotes::feed().
    void deal_heard(HeardNotes& notes) noexcept EVENFLOW_REALTIME;
    void deal_layer(LayerNotes& notes) noexcept EVENFLOW_REALTIME;

    // Audio thread: ends every sounding MIDI note at the block's first frame,
    // and drops the gates of the pitch and gate devices (CV-7).
    void silence_midi(std::span<MidiBuffer* const> ports,
                      std::span<const TrackInstrument> instruments) noexcept EVENFLOW_REALTIME;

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

    // Audio thread: scales the `frames` frames that run_modulation() was last called for, of
    // Main's sum and what is added to it, by Main's volume (MIX-7, MIX-14).
    void apply_main_volume(std::span<double* const> sounds,
                           std::size_t frames) noexcept EVENFLOW_REALTIME;

    // Launches the Scene's row, or with `group` what it has of that Group's tracks.
    void launch_row(SceneId scene, std::optional<TrackId> group, std::optional<Tick> asked,
                    double velocity) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] TrackNode* find(TrackId id) noexcept EVENFLOW_REALTIME;
    // A Layer of a Stack on any track or Main; null if none has it.
    [[nodiscard]] LayerNode* find_layer(LayerId id) noexcept;
    // The level of a Device, on a track or on Main; null if it is on none.
    [[nodiscard]] Chain::DeviceLevel* find_level(DeviceId id) noexcept;
    [[nodiscard]] const TrackNode* find(TrackId id) const noexcept EVENFLOW_REALTIME;

    // Audio thread, as this graph replaces `previous`: each track found in
    // both takes over its playback from `previous` and fades out the clips no
    // longer on it; every track of `previous` not here (a removed track) fades
    // out where it is, and the audio thread keeps rendering `previous` until
    // it is silent. So does a track whose Instrument is no longer here (RT-2),
    // unless plugins of its chain still are: those this graph runs.
    // UI thread, before it plays: take_over_from() is then for the plugins and for what the
    // clips have read, and all else begins as if there had been no graph before.
    void begin_anew() noexcept { anew_ = true; }
    void take_over_from(RenderGraph& previous, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;

private:
    friend class GraphBuilder;
    // Empty nodes, for the builder to fill (graph_builder.hpp).
    RenderGraph(std::size_t tracks, std::size_t cv_lines, std::size_t hardware,
                double sample_rate);

    // Adds a voice's pitch to `volts` where a per-voice Source moves it (VOX-3): by the value
    // of the note it plays, among `voices`, which are its track's.
    void add_voice_pitch(const NoteVoices& voices, PitchGateNode::Rendered& voice, const PitchTable& table, double* volts,
                         std::size_t count) noexcept EVENFLOW_REALTIME;
    // Its effect of Evenflow's own with that id, in any chain; null if none.
    [[nodiscard]] EffectNode* effect_node(DeviceId device) noexcept;

    // Renders the voices of every pitch and gate device, and hands what they put
    // out to the modulation (CV-17).
    void render_voices(std::size_t first, std::size_t frames,
                       double seconds_per_frame) noexcept EVENFLOW_REALTIME;
    // Makes the lines dynamic whose CV levels modulation moves (MOD-13).
    void follow_modulated_levels() noexcept EVENFLOW_REALTIME;
    // Sized once at compile time: TrackNode holds atomics, so it never moves.
    std::vector<TrackNode> tracks_;
    std::vector<TrackNode*> note_order_; // each after the one whose notes it takes
    std::vector<TrackInstrument> instruments_;
    MainNode main_;
    std::vector<SceneNode> scenes_;
    LoopRange range_;
    std::optional<LoopRange> loop_;
    std::vector<Tick> stops_; // upwards
    TempoMap song_;
    std::vector<CvLine> cv_lines_;
    std::vector<CvLevelNode> cv_levels_;
    // The mapped Macros of every Stack (MAC-1), with their controls, which the UI thread
    // sets at any time (set_mixer()).
    struct MacroNode {
        MacroId id{};
        DestinationValues::Index index = 0;
        std::unique_ptr<std::atomic<double>> value = std::make_unique<std::atomic<double>>(0.0);
    };
    std::vector<MacroNode> macros_;
    std::vector<HardwareNode> hardware_;
    double sample_rate_ = 48000.0;
    struct MidiOutputNode {
        bool sends_clock = false;
        bool used = false;       // it sends clock, or is a track's output
        std::int64_t offset = 0; // in frames
        std::size_t delay = 0;   // latency_ and the offset
    };
    std::vector<MidiOutputNode> midi_outputs_; // one for each MIDI output port
    std::vector<MidiSourceDelay> midi_source_delays_;
    std::vector<std::size_t> midi_input_delays_; // in frames, for each MIDI input port
    std::vector<ControllerNode> controllers_;
    std::vector<ControllerPlace> controller_places_;
    std::vector<std::size_t> busy_controllers_;
    std::vector<std::uint64_t> last_moves_; // by the places of their Destinations
    std::size_t next_calm_controller_ = 0;
    // For each first byte of a message.
    std::array<std::vector<std::size_t>, 128> controllers_by_number_;
    std::vector<TriggerNode> triggers_;
    std::vector<PadNode> pads_;
    std::vector<std::uint8_t> midi_inputs_mpe_; // whether each is set to MPE, the same
    std::vector<std::int64_t> midi_inputs_early_; // how much earlier they count, the same
    ClockSource clock_source_;
    std::optional<CvClockInputs> cv_clock_;
    std::int64_t clock_offset_ = 0;
    // The modulation, and the value of every Destination there is.
    DestinationValues destinations_;
    // What notes are tuned by, which those who play them point to (SCL-3).
    std::vector<std::shared_ptr<const Tuning>> tunings_;
    // What a follower listens to (FOL-1), copied where it is taken.
    struct FollowerTap {
        DestinationValues::SourceIndex source = 0;
        TrackNode* track = nullptr; // null: Main
        TapPoint tap = TapPoint::before_effects;
        std::vector<double> left;
        std::vector<double> right;
        bool sounds = false; // whether they hold the latest sound
    };
    std::vector<FollowerTap> taps_;
    void give_sound(FollowerTap& tap) noexcept EVENFLOW_REALTIME;
    std::vector<bool> splits_;    // splits(), by stage
    std::size_t stage_count_ = 0; // of the graph alone
    bool in_time_ = true;         // check_stages()
    std::size_t block_frames_ = 0;
    // A gate that a track's notes or launches press (TOOL-47), and that track, or an effect that
    // is one (GAT-3).
    struct GateLink {
        DestinationValues::SourceIndex source = 0;
        TrackNode* track = nullptr;
        EffectNode* effect = nullptr;
        bool of_notes = true;
    };
    std::vector<GateLink> gates_;
    // Presses each of gates_ on the frames of its track's notes or launches that fall in the
    // `frames` from `first` on.
    void press_gates(std::size_t first, std::size_t frames) noexcept EVENFLOW_REALTIME;
    // The same of one.
    void press_gate(const GateLink& link, std::size_t first, std::size_t frames) noexcept
        EVENFLOW_REALTIME;
    std::vector<std::unique_ptr<HeardNotes>> heard_notes_;
    std::vector<std::unique_ptr<LayerNotes>> layer_notes_; // the outer ones first
    [[nodiscard]] NoteTime note_time() const noexcept EVENFLOW_REALTIME;
    void end_layer_notes(LayerNotes& notes, std::span<const TrackInstrument> instruments,
                         std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    void play_heard(HeardNotes& notes, HeardNotes::From& from, std::uint32_t frame,
                    std::uint8_t pitch, std::uint8_t velocity, double tune) noexcept
        EVENFLOW_REALTIME;
    void end_heard(const HeardNotes& notes, HeardNotes::From& from, std::uint32_t frame,
                   std::uint8_t pitch, std::span<const TrackInstrument> instruments) noexcept
        EVENFLOW_REALTIME;
    void end_all_heard(HeardNotes& notes, std::span<const TrackInstrument> instruments) noexcept
        EVENFLOW_REALTIME;
    // What render_midi() was last given, until the block's end.
    struct Dealing {
        const TransportBlock* block = nullptr;
        std::span<const LiveMidiEvent> live;
        TrackId selected{};
        std::span<MidiBuffer* const> ports;
        std::span<const TrackInstrument> instruments;
    };
    Dealing dealing_;
    std::size_t run_from_ = 0; // the first of the frames that run_modulation() is for
    void deal_notes(TrackNode& track) noexcept EVENFLOW_REALTIME;
    // Plays the track's clips, previews and input with `notes`, into `into`.
    void play_notes(TrackNode& track, TrackNotes& notes, const MidiDestination& to,
                    const NoteOutputs& into) noexcept EVENFLOW_REALTIME;
    // What the track's MIDI effects make of them.
    [[nodiscard]] MadeNotes make_notes(TrackNode& track) noexcept EVENFLOW_REALTIME;
    // The same for the tracks where it goes by nothing but the track itself, side by side.
    // deal_notes() hands it out after that, one track after the other.
    void make_ahead(WorkerPool* pool) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool can_make_ahead(const TrackNode& track) const noexcept EVENFLOW_REALTIME;
    // A Lane that rests while its track is with the Grid (AUT-9): where it is played.
    struct LaneLink {
        TrackNode* track = nullptr;
        DestinationValues::Index place = 0;
        // What it was told last. It is told of changes only: the lanes are many and far apart.
        std::optional<bool> counts{};
    };
    std::vector<LaneLink> lanes_;
    // The Clip Automation of a Track's clips (CLA-1): where it is played, and what the Track
    // plays in the frames being run.
    struct ClipLink {
        TrackNode* track = nullptr;
        std::vector<DestinationValues::Index> places;
        // Its Clip Modulation Sources (CLM-1).
        std::vector<DestinationValues::SourceIndex> sources;
        std::vector<ClipPart> parts;
    };
    std::vector<ClipLink> clip_links_;
    // Tells each whether it counts in the `frames` from `first` on. The tracks' clips have
    // begun the block.
    void let_lanes_count(std::size_t first, std::size_t frames) noexcept EVENFLOW_REALTIME;
    // The time (tempo and transport) of the block being rendered, for the
    // built-in effects as for the modulation.
    ModulationTime modulation_time_{};
    struct Watched {
        std::shared_ptr<ScopeFeed> feed{}; // none while there is nothing to show
        std::uint32_t number = 0;
        std::array<std::optional<std::size_t>, scope_traces> lines{}; // Hardware CV outs
        std::vector<double> volts{};
    };
    Watched watched_{};
    std::vector<std::shared_ptr<VoltageTape>> tapes_;
    mutable std::vector<double> taped_; // in volts, or on the travel, for read_tape()
    // What the plugins are told of the transport in those frames (ChainBlock).
    const RecentTransport* recent_transport_ = nullptr;
    std::int64_t ago_ = 0;
    DeviceInputs device_inputs_{};
    // Its Hardware Instruments with notes: those of `hardware_ways_` are on, in this block.
    struct HardwareSender {
        HardwareWay way;
        TrackId track{};
        EffectNode* device = nullptr;
        PortNotes* notes = nullptr;
        bool in_time = false; // it has an input, and its notes leave at once
    };
    std::vector<HardwareSender> hardware_senders_;
    std::vector<HardwareSend*> hardware_sends_; // of its Hardware Effects
    std::vector<HardwareWay> hardware_ways_;
    HardwareNotes hardware_notes_;
    DeviceId listened_{};     // listen_to()
    std::size_t latency_ = 0; // how late the sum leaves Main's chain
    DelayLine<1> click_delay_;
    bool has_cue_ = false;          // whether there is a cue output (CUE-1)
    std::vector<double> cue_left_;  // one track's at a time, in add_cued()
    std::vector<double> cue_right_;
    std::size_t click_ahead_ = 0; // as with HardwareNode::ahead
    // A newer graph has taken over: this one only fades out, and plays no
    // notes.
    bool replaced_ = false;
    bool anew_ = false;
    LaunchQuantization project_quantization_;
    bool holds_recordings_ = false; // into Slots
};

} // namespace evenflow::engine
