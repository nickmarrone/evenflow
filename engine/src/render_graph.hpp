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
// stopping a track, so the audio thread only counts ticks. Each track's
// TrackPlayer decides from those when a launch or a stop takes effect.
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
// (PLG-24), first (prepare_plugins()); the BlockRenderer then runs the chains in
// rounds (send_plugins()). A chain is cut into runs of consecutive plugins in
// one Sandbox, fixed when the graph is compiled; round n hands the n-th run of
// every chain to its Sandbox, every Sandbox with work in the round is submitted
// before any is waited for, and the next round starts from what the last gave.
// A chain in one Sandbox is one run, so one round trip, whatever the other
// chains do; a chain across k runs costs k rounds, in the block, with no added
// latency. The mix then takes those tracks' sound from the Sandboxes' output.
//
// The effects that come with Evenflow take their place in those chains too
// (effect_node.hpp), but run here, between the runs of plugins. Their settings are
// atomics, like the mixer's.
//
// A Group (GRP-1) is a track whose sound is the sum of the tracks in it, so it
// needs them done first. The tracks therefore render in stages (mix_routes.hpp),
// and each of these steps is for the tracks of one stage: the next begins when
// their sound is there, its chains in rounds of their own.
//
// The effects on Main (MIX-7) are one more chain, whose input is the sum of the
// tracks in no Group: once they are done, it plays in rounds of its own (prepare_main(),
// send_main()), and its output takes the sum's place (finish_main()). It is held
// as a TrackNode that has only a chain. Only the graph in play runs it, on what
// all graphs add to the sum, so what an edit removed fades out through it.
//
// All that goes into one sum, a Group's or Main's, arrives there as late as the
// latest of it (LAT-1), fixed when the graph is compiled: a chain's plugins are
// late by what they report, which a Group's adds to what it takes in, and a delay
// line between the chain and the strip makes up the rest. A skipped plugin counts as reporting its latency though it adds none
// (TRK-3), so switching it moves nothing. What Main's chain reports comes on top,
// with a delay line of its own after it. The metronome, which does not go through
// that chain, is as late as Main.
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
// Everything that touches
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

#include "effect_node.hpp"
#include "instrument_notes.hpp"
#include "mix_routes.hpp"
#include "pitch_gate_voices.hpp"
#include "send_node.hpp"
#include "track_notes.hpp"
#include "track_player.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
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

// A plugin in a track's chain (TRK-1), or in Main's.
struct PluginNode {
    DeviceId id{};
    // Null: missing, or it did not load; the track then plays silence (PLG-50).
    // Also null while `loading`, and once it `crashed`.
    std::shared_ptr<HostedPlugin> plugin;
    // Whether it is the track's Instrument.
    bool is_instrument = false;
    // Switched off (TRK-3): it is given no block, and its input passes through.
    // The instance stays loaded and held, so switching it on needs no load.
    bool enabled = true;
    // Still being loaded off the audio thread (PLG-13): until it is ready the
    // device is left out of the chain and its input passes through (TRK-3).
    bool loading = false;
    // Its Sandbox failed (PLG-12): the track plays silence until it is reloaded.
    bool crashed = false;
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
    // Should run but cannot: not installed, it would not load (PLG-50), or it
    // crashed (PLG-12).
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
    void render_reset(bool starts, std::size_t from, std::size_t count, double seconds_per_frame,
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
    // Its clips: which plays, which waits, and their sound or notes.
    TrackPlayer player;
    // A MIDI Track's previewed notes, and what sounds of these, of its clips'
    // and of its input's.
    NotePreviews previews;
    TrackNotes notes;
    // What it heard of the MIDI input ports in the last block.
    HeardMidi hearing;
    // What mute and solo do to the track: 1 while it is heard, 0 while it is not. Its
    // volume and pan come on top, from the graph's DestinationValues.
    GainRamp audible;
    // Where its sound went until the last edit that moved it to another Group, or
    // out of one, and how much of it has moved since: 0 to 1. Settled at any other
    // time.
    TrackId former_output = main_track;
    GainRamp moved;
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
};

// A track's part of the block being rendered, each buffer at least as long as
// the longest block (RenderGraph::reserve_block()). Only the thread rendering
// the track writes it; the sum it goes into takes it from there (add_inputs()).
struct TrackBlock {
    // Where the sound comes from, and the last plugin of the chain sent to its
    // Sandbox so far (PluginChain::sent), whose output is the track's sound once
    // the last run is done, and the input of the next run before that.
    PluginChain chain = PluginChain::none;
    const HostedPlugin* chain_tail = nullptr;
    // The track's sound before its strip, and what the strip makes of it.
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
    enum class Strip : std::uint8_t {
        silent, // nothing
        steady, // the same gains all along: `left_gain` and `right_gain`
        moving, // a gain for each frame: `left_gains` and `right_gains`
    };
    Strip strip = Strip::silent;
    double left_gain = 0.0;
    double right_gain = 0.0;
    std::vector<double> left_gains;
    std::vector<double> right_gains;
    // What of these mute and solo make, the same on both sides: `audible`, or
    // while `audible_moves` one for each frame. Not for a `silent` one.
    bool audible_moves = false;
    double audible = 0.0;
    std::vector<double> audibles;
    // While the track moves from one sum to another (TrackPlaying::moved): how much
    // of it has, for each frame.
    bool moving = false;
    std::vector<double> moved;
    // Whether solo lets it be heard: it is soloed, or in a Group that is, or a
    // Group that holds a track that is.
    bool in_solo = false;
};

struct TrackNode {
    TrackId id{};
    TrackKind kind = TrackKind::audio;
    // The Group it is in, in the same graph: null if in none.
    TrackNode* group = nullptr;
    std::vector<ClipNode> clips;
    // Where a MIDI Track sends its notes (TRK-12).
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
    // The effects of the chain that come with Evenflow, in chain order.
    std::vector<EffectNode> effects;
    // The notes on their way to the Instrument, plugins.front(): null without
    // one, or if it did not load. Kept while the Instrument is switched off
    // (its notes are then dropped, and the ends owed to it wait).
    std::unique_ptr<InstrumentNotes> instrument_notes;
    // A MIDI Track's pitch and gate device, in place of an Instrument (CV-10):
    // null without one. It has no plugin, so the track has no chain.
    std::unique_ptr<PitchGateNode> pitch_gate;
    // The track's clock output devices (CV-30), on an Audio or a MIDI Track.
    std::vector<ClockNode> clocks;
    // The track's volume, pan and mute among the graph's DestinationValues (MIX-6).
    DestinationValues::Index volume = 0;
    DestinationValues::Index pan = 0;
    DestinationValues::Index mute = 0;
    // Set by the UI thread at any time (RenderGraph::set_mixer()).
    MixerSettings mixer;
    // Its Sends, in the order of the Returns: only those in use (SEND-7).
    std::vector<SendNode> sends;

    TrackPlaying playing;
    TrackBlock block;
    MixPlace place;
    // How many frames late the sound is that it starts from: what a Group, a Return
    // or Main takes in (LAT-1).
    std::size_t input_latency = 0;
    // Holds the track's sound back until it is as late as all that goes into the
    // same sum (LAT-1).
    DelayLine<2> delay;

    // Whether this graph runs the plugins: a newer graph that takes the track
    // over runs them from then on, so no instance runs twice in a block.
    bool plugins_live = true;
    // An edit took the Instrument away, or the track while its sound was held
    // back, so this graph, being replaced, fades the track out (RT-2).
    bool leaving = false;
    // The track goes on in a newer graph: here it is silent, unless it is `leaving`.
    bool gone_on = false;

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

    // Where its sound goes: the Group it is in, or Main.
    [[nodiscard]] TrackId output() const noexcept EVENFLOW_REALTIME
    {
        return group != nullptr ? group->id : main_track;
    }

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

    // UI thread, once its chain is complete: cuts it into runs (PLG-11), and finds
    // out which each effect comes before.
    void number_runs();
    // Audio thread: puts a sound through the effects that come before that run
    // (EffectNode::before_run).
    void run_effects(std::uint32_t run, const DestinationValues& values, double* left,
                     double* right, std::size_t frames,
                     std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Audio thread: whether an effect still sounds of what went in before (FX-5).
    [[nodiscard]] bool effects_ring() const noexcept EVENFLOW_REALTIME
    {
        return std::any_of(effects.begin(), effects.end(),
                           [](const EffectNode& effect) { return effect.rings(); });
    }
    // Audio thread: what the chain's last run so far put out, into `left` and
    // `right` (PluginChain::sent).
    void take_output(double* left, double* right, std::size_t frames) const noexcept
        EVENFLOW_REALTIME;
    // Audio thread: RenderGraph::plugins_late() for its chain.
    void plugins_late(std::uint32_t round, const Sandbox& sandbox) noexcept EVENFLOW_REALTIME;
    // Whether no plugin of its chain is missing (PLG-50) or crashed (PLG-12).
    [[nodiscard]] bool can_play() const noexcept
    {
        return std::none_of(plugins.begin(), plugins.end(),
                            [](const PluginNode& plugin) { return plugin.missing(); });
    }

    // Audio thread: whether it has a sound to start from in this block: what a Group
    // or a Return takes in, or clips.
    [[nodiscard]] bool has_sound() const noexcept EVENFLOW_REALTIME;
    // Audio thread: whether a Send still holds some of its sound back.
    [[nodiscard]] bool sends_wait() const noexcept EVENFLOW_REALTIME
    {
        return std::any_of(sends.begin(), sends.end(), [](const SendNode& send) {
            return !send.delay.drained();
        });
    }
    // Audio thread: puts that into its block.
    void render_sound(std::size_t frames, std::size_t fade_frames,
                      double ticks_per_frame) noexcept EVENFLOW_REALTIME;
    // Audio thread: in place of that, while there is none.
    void skip_sound(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;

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
// in the track's list, or stops the track.
struct SceneEntry {
    static constexpr std::size_t stop = static_cast<std::size_t>(-1);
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
    // port's position in its list being its index (TRK-10, TRK-12). The ports'
    // offsets are in frames at `sample_rate`.
    // Each track's plugins play the instances `resolve` gives (none: every
    // plugin is missing), and an Audio Track's clips in High quality play
    // through the stretchers `stretchers` gives for the track (none: they play
    // with Repitch). UI thread; allocates.
    RenderGraph(const Project& project, const AudioSelector& select,
                std::span<const CvOutput> cv_outputs = {},
                std::span<const MidiOutputPort> midi_ports = {},
                std::span<const MidiInputPort> midi_inputs = {}, double sample_rate = 0.0,
                const PluginResolver& resolve = {}, const StretcherSelector& stretchers = {});

    [[nodiscard]] std::span<TrackNode> tracks() noexcept { return tracks_; }
    // Audio thread: its routes are made, and lead to no other graph (mix_routes.hpp).
    bool routed_alone = false;
    // Main, as the end of the routes.
    [[nodiscard]] TrackNode& main_node() noexcept EVENFLOW_REALTIME { return main_; }
    // Main's effects, in chain order.
    [[nodiscard]] std::span<PluginNode> main_plugins() noexcept { return main_.plugins; }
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
    // How many frames later than they arrive the messages of the MIDI input port
    // at this index count (SYNC-3).
    [[nodiscard]] std::size_t midi_input_delay(std::size_t port) const noexcept EVENFLOW_REALTIME
    {
        return port < midi_input_delays_.size() ? midi_input_delays_[port] : 0;
    }
    // The index of the MIDI input port that is the clock source, if one is (SYNC-10).
    [[nodiscard]] std::optional<std::size_t> clock_source() const noexcept EVENFLOW_REALTIME
    {
        return clock_source_;
    }
    // How many frames later than they arrive its messages count, or with a minus
    // earlier (SYNC-3).
    [[nodiscard]] std::int64_t clock_offset() const noexcept EVENFLOW_REALTIME
    {
        return clock_offset_;
    }
    // The Project's time signature when compiled (TR-5).
    [[nodiscard]] const TimeSignature& time_signature() const noexcept { return time_signature_; }
    // Audio thread, before a block: what the user asks for at tick `asked`, the
    // block's first. It takes effect on the next boundary from there of its
    // launch quantization, or at once without any (TR-12). Without `asked` the
    // transport is stopped, and it waits for that to play (TR-3). Nothing happens
    // for an id the graph does not have.
    void launch_clip(TrackId track, ClipId clip, std::optional<Tick> asked) noexcept
        EVENFLOW_REALTIME;
    // With the Project's launch quantization (GRID-3). A Group's tracks too
    // (GRP-6).
    void stop_track(TrackId track, std::optional<Tick> asked) noexcept EVENFLOW_REALTIME;
    // As one action (GRID-10, GRID-11): every launch and stop waits for the same
    // boundary, with the Project's launch quantization.
    void launch_scene(SceneId scene, std::optional<Tick> asked) noexcept EVENFLOW_REALTIME;
    // Only of the tracks in this Group (GRP-6).
    void launch_group(TrackId group, SceneId scene, std::optional<Tick> asked) noexcept
        EVENFLOW_REALTIME;
    // Copies the mixer's settings from `project` to this graph's tracks, found
    // by id, and to Main. UI thread, any time, even while the graph plays: it
    // only stores to atomics. A track the graph does not have is skipped (it
    // needs a new graph first, see Engine::update()).
    void set_mixer(const Project& project) noexcept;
    // Whether it holds every Send of `project` that is turned up (SEND-7). UI thread.
    [[nodiscard]] bool has_sends_of(const Project& project) const noexcept;
    // Audio thread: whether any track is soloed (MIX-4).
    [[nodiscard]] bool any_solo() const noexcept EVENFLOW_REALTIME;
    // Audio thread, before the first stage of a block: finds out which tracks solo
    // lets be heard (TrackBlock::in_solo).
    void follow_solo() noexcept EVENFLOW_REALTIME;
    // After a block: what its tracks' clips left to do before the next, as
    // TrackPlayer::steps_left().
    std::size_t steps_left(std::span<Stretcher*> into) const noexcept EVENFLOW_REALTIME;

    // UI thread, while the graph is not played or before it is handed over:
    // makes room in every track for blocks of up to `frames` frames.
    // Allocates.
    void reserve_block(std::size_t frames);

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

    // Audio thread, before anything else of the next `frames` frames: runs the
    // modulation and works out every Destination's value for them (MOD-13), which
    // the functions below then read. They are those of the device block from frame
    // `first` on, after render_midi(): every pitch and gate device's voices are
    // rendered for them, whether or not their outputs go anywhere.
    // `seconds_per_frame` turns the retrigger gap into frames, too. The synced LFOs
    // are where `transport`, which is for the whole device block, is (LFO-7).
    void run_modulation(const TransportBlock& transport, std::size_t first, std::size_t frames,
                        double seconds_per_frame, std::size_t ramp_frames) noexcept
        EVENFLOW_REALTIME;
    // Audio thread, before run_modulation(): starts a free-running LFO's cycle
    // again (LFO-8).
    void retrigger(ModulatorId lfo) noexcept EVENFLOW_REALTIME { destinations_.retrigger(lfo); }
    // Any thread: a Destination's value at the last frame run, in its own units,
    // or nothing while no modulation moves it (MOD-6).
    [[nodiscard]] std::optional<double>
    modulated(const ModulationDestination& destination) const noexcept
    {
        return destinations_.modulated(destination);
    }

    // The same for a setting of an effect, in the unit the setting is in.
    [[nodiscard]] std::optional<double>
    modulated_setting(const EffectSettingDestination& setting) const noexcept;

    // Audio thread: renders `frames` frames of every track of `stage`, in parallel
    // on `bus.pool` (none: on this thread), and works out what its strip's volume,
    // pan, mute and solo make of them (`any_solo` is the answer for the graph in
    // play). What they go into adds them after that (add_inputs()); nothing is
    // limited (SIG-2). Gains change over `ramp_frames` frames. Each track's level,
    // as it adds to the sum, is measured and published (MIX-5). `frames` is at
    // most what reserve_block() made room for.
    void mix_tracks(std::size_t stage, const MixBus& bus, std::size_t frames, bool any_solo,
                    std::size_t fade_frames, std::size_t ramp_frames,
                    double ticks_per_frame) noexcept EVENFLOW_REALTIME;
    // Audio thread, once a block, before mix_tracks() of the same stage: renders the
    // next `frames` frames of each track there with plugins into its own buffers,
    // in parallel on `bus.pool` (RT-3), and decides whose chain can play: one
    // with a missing plugin cannot, and plays silence (its notes are dropped).
    // A MIDI Track's clips play nothing here: its Instrument gets silence.
    // Returns whether any chain is to be sent.
    bool prepare_plugins(std::size_t stage, const MixBus& bus, std::size_t frames,
                         std::size_t fade_frames, double ticks_per_frame) noexcept EVENFLOW_REALTIME;
    // Audio thread, after prepare_plugins(), for round 0, 1, 2... of the stage:
    // adds the `round`-th run of each chain there that is still to play to its
    // Sandbox's block, opened through `sandboxes` for the device block's frames
    // from `first` on, with the plugins' parameter values and modulation (PLG-23). Round 0 hands over the chain's audio, or the notes for
    // its Instrument; a later round takes the output of the run before, which
    // the last round's wait has made ready. A chain whose Sandbox is late plays
    // silence (PLG-12). Returns whether any chain has more runs for a later
    // round.
    bool send_plugins(std::size_t stage, std::uint32_t round, BlockSandboxes& sandboxes,
                      std::size_t first, std::size_t frames,
                      std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Audio thread: `sandbox` missed the block in `round` of `stage`, so the chains
    // that had a run in it then play silence (PLG-12). The others play on.
    void plugins_late(std::size_t stage, std::uint32_t round, const Sandbox& sandbox) noexcept
        EVENFLOW_REALTIME;

    // Main's chain of effects (MIX-7), once all that goes into Main is added up, on
    // the graph in play only. prepare_main() takes the sum in `bus` and
    // returns whether the chain is to be sent; send_main() and main_late() are to
    // it as send_plugins() and plugins_late() to the tracks' chains, in rounds of
    // their own from 0; finish_main() puts what the chain made of the sum in its
    // place, silence if it cannot play (PLG-50, PLG-12). It is for every block,
    // sent or not, as it also holds the sum back by what switched-off effects
    // report (TRK-3).
    bool prepare_main(const MixBus& bus, std::size_t frames, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    bool send_main(std::uint32_t round, BlockSandboxes& sandboxes, std::size_t first,
                   std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    void main_late(std::uint32_t round, const Sandbox& sandbox) noexcept EVENFLOW_REALTIME;
    void finish_main(const MixBus& bus, std::size_t frames, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;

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

    // Launches the Scene's row, or with `group` what it has of that Group's tracks.
    void launch_row(SceneId scene, std::optional<TrackId> group,
                    std::optional<Tick> asked) noexcept EVENFLOW_REALTIME;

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
    // Finds the Sends that close a loop of Returns (SEND-6).
    void find_loops();
    // Whether what goes into the Return `from` goes on into `to`, by the Sends that
    // close no loop.
    [[nodiscard]] bool leads_to(TrackId from, TrackId to) const;
    // Works out the latency to compensate, gives every path its delay, and tells
    // the modulation how late the audio is at each Destination (MOD-14).
    void compensate_latency();
    // The same for the parameters of a chain's plugins, whose input is `late`
    // frames late.
    void compensate_parameters(const TrackNode& node, std::size_t late);
    // Gives the modulation the Base Values of a chain's parameters and settings.
    void set_device_bases(const TrackNode& node) noexcept EVENFLOW_REALTIME;
    // send_plugins() for one chain.
    bool send_chain(TrackNode& node, std::uint32_t round, BlockSandboxes& sandboxes,
                    std::size_t first, std::size_t frames,
                    std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Makes the lines dynamic whose CV levels modulation moves (MOD-13).
    void follow_modulated_levels() noexcept EVENFLOW_REALTIME;

    // Sized once at compile time: TrackNode holds atomics, so it never moves.
    std::vector<TrackNode> tracks_;
    // Main as far as it is like a track: only its plugins, its delay, its place in
    // the mix and the sound in its block are used.
    TrackNode main_;
    std::vector<SceneNode> scenes_;
    std::vector<CvLine> cv_lines_;
    std::vector<CvLevelNode> cv_levels_;
    struct MidiOutputNode {
        bool sends_clock = false;
        bool used = false;       // it sends clock, or is a track's output
        std::int64_t offset = 0; // in frames
        std::size_t delay = 0;   // latency_ and the offset
    };
    std::vector<MidiOutputNode> midi_outputs_; // one for each MIDI output port
    std::vector<std::size_t> midi_input_delays_; // in frames, for each MIDI input port
    std::optional<std::size_t> clock_source_;
    std::int64_t clock_offset_ = 0;
    // The modulation, and the value of every Destination there is.
    DestinationValues destinations_;
    std::atomic<double> main_gain_{1.0};
    GainRamp main_ramp_;
    std::size_t latency_ = 0; // how late the sum leaves Main's chain
    DelayLine<1> click_delay_;
    // A newer graph has taken over: this one only fades out, and plays no
    // notes.
    bool replaced_ = false;
    TimeSignature time_signature_;
    // Ticks between the boundaries of the Project's launch quantization, which a
    // stop or a Scene waits for (GRID-3); 0 for at once.
    Tick project_step_ = 0;
};

} // namespace evenflow::engine
