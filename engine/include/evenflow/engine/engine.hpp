// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/graphs_in_play.hpp>
#include <evenflow/engine/level_meter.hpp>
#include <evenflow/engine/main_outputs.hpp>
#include <evenflow/engine/metronome.hpp>
#include <evenflow/engine/midi_clock.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_delay.hpp>
#include <evenflow/engine/midi_ports.hpp>
#include <evenflow/engine/performance_monitor.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/problem.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/spsc_queue.hpp>
#include <evenflow/engine/transport.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::engine {

class RenderGraph;
class LiveMidi;
class BlockSandboxes;
class StretcherPool;
struct PitchSetting;
struct TrackNode;

// A launch or stop on its way from the UI thread to the audio thread (used
// inside Engine).
struct ClipCommand {
    enum class Kind : std::uint8_t { launch, stop, launch_scene, launch_group };
    Kind kind = Kind::launch;
    TrackId track{};
    ClipId clip{};
    SceneId scene{}; // for launch_scene and launch_group, whose `track` is the Group
};

// A note to preview on its way from the UI thread to the audio thread (used
// inside Engine).
struct PreviewCommand {
    TrackId track{};
    std::uint8_t pitch = 0;
    std::uint8_t velocity = 0;
};

// A pitch bend for a MIDI Track's pitch and gate device on its way from the UI
// thread to the audio thread (used inside Engine).
struct BendCommand {
    TrackId track{};
    double bend = 0.0;
};

// What a track is playing, as the audio thread last reported it.
struct TrackPlayback {
    // The clip playing, if any (a clip fading out after a stop is not).
    std::optional<ClipId> clip;
    // How far it is through the part that plays, from its start marker to its
    // end, or with a loop to the loop's end: 0 to 1.
    double progress = 0.0;
    // The clip launched to play from the next quantization boundary, if any
    // (GRID-5).
    std::optional<ClipId> pending;
};

// The engine: everything that makes sound, driven block by block by an audio
// device (or the offline renderer) through the AudioCallback interface.
//
// It owns the Project's transport (TR-1), which advances with every block,
// and plays the Project's clips from a render graph (ADR 0007): the UI thread
// compiles the Project with update() after every edit and hands the graph
// over; the audio thread swaps it in at the start of its next block, carrying
// each track's playback over, and hands the graph it replaced back to be
// freed on the UI thread by reclaim(). Launch and stop are commands through a
// lock-free queue, read at the start of the next block; there they take
// effect at once or wait, pending, for the next boundary of their launch
// quantization, and then take effect on its exact sample (TR-10..12,
// GRID-5). The tracks sum into Main, on the two outputs
// chosen for it (TRK-13), in 64-bit accumulators (SIG-4); with nothing playing every block is
// exact digital silence (SIG-3).
//
// A MIDI Track without an Instrument plays its clips out of the device's MIDI
// output ports (TRK-12): each track names the port and channel it sends to,
// and each message leaves with the frame of its tick inside the block (SYNC-6,
// TR-6). A clip launches, replaces another and stops on the same boundaries as
// an audio clip, and every note that starts is ended, whatever ends the clip
// (MID-11). A MIDI Track takes part in Scene launches like any other.
//
// Each track's mixer strip (volume, pan, mute, solo) and Main's volume come
// from the Project (MIX-1..4, MIX-7) and sit between a track's clips and
// Main: the track's stereo output is scaled by its strip, and the products are
// added to Main, in track order, without limiting (SIG-2). A fader move does
// not recompile the graph: update_mixer() stores the Project's mixer values
// in atomics the graph owns, the audio thread reads them at the start of each
// block, and it moves each gain to its new value in a straight line over
// mixer_ramp_seconds, so mute, solo and faders never click.
//
// A clip whose file is at another sample rate than the device's plays from a
// copy converted to the device rate with high-quality interpolation (AUD-5),
// made on the UI thread in update() (and again in prepare() if the rate
// changed), never on the audio thread. The copy is kept for as long as the
// Project holds the clip.
//
// Notes that come in on a MIDI input port play on each MIDI Track that listens
// to it (MID-40), as a clip's would and alongside them, whether or not the
// transport runs: each on the frame one buffer after it arrived (SYNC-6, see
// AudioBlock::midi_inputs). One that sounds ends at once when its track stops
// listening: by its monitor, the selection, or a change of its input.
//
// Edits never click (RT-2): a clip that is removed, replaced, or stopped
// fades out over fade_seconds; clips an edit leaves alone play on unchanged.
//
// A track's plugins (an Audio Track's effects; a MIDI Track's Instrument and
// the effects after it) run in Sandbox processes (ADR 0005, PLG-10, PLG-11),
// loaded by update() from the plugins set_plugin_hosting() names: one shared
// Sandbox, one for each vendor, or one for each plugin, as the hosting says
// (plus the plugins it sets to run alone). Each block the tracks with plugins
// hand their audio, or the notes for their Instrument on their frames with
// note ids (PLG-24), to their Sandboxes, which process every chain while the
// engine waits, and their sound in the mix is what comes back: no latency is
// added. Every Sandbox with work is handed its block before any is waited for,
// so they run at once, and all waits end by one deadline for the block. A chain
// of plugins across Sandboxes runs in the block too, in rounds: one round trip
// for each run of consecutive plugins in one Sandbox (see render_graph.hpp). The
// wait is bounded: a Sandbox that misses it leaves its own plugins' tracks
// silent, without stalling the rest or the other Sandboxes (PLG-12), and posts
// a sandbox_late problem, once for each Sandbox; until it has caught up it is
// not waited for again. A missing plugin silences its track and posts missing_plugin
// (PLG-50). An Instrument an edit takes away fades out like a removed clip. A
// track with an Instrument sends no notes to a MIDI output port (TRK-12).
//
// The UI-thread functions (update, launch_clip, stop_track, reclaim,
// playback) must be called from one thread at a time, normally the UI thread.
// The device must be stopped before the engine is destroyed.
class Engine final : public AudioCallback {
public:
    // How long a removed, replaced or stopped clip takes to fade out: a few
    // milliseconds (RT-2; proposed).
    static constexpr double fade_seconds = 0.004;
    // How long a gain takes to reach a new mixer value: a few milliseconds,
    // short enough to feel immediate and long enough not to click (proposed).
    static constexpr double mixer_ramp_seconds = 0.005;
    // How long a previewed note sounds (MID-28): a short fixed time, so that
    // every one ends by itself (proposed).
    static constexpr double preview_seconds = 0.25;

    Engine();
    // With another time source for the dropout and CPU load measurement
    // (RT-4), so a test can stall a block deterministically.
    explicit Engine(PerformanceMonitor::Clock clock);
    ~Engine() override;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    Engine(Engine&&) = delete;
    Engine& operator=(Engine&&) = delete;

    // Throws std::invalid_argument unless format.sample_rate rounds to a whole
    // number of samples a second that fits in 32 bits: the transport's exact
    // time keeping needs one, and every supported rate is (IO-3). If the rate
    // differs from the one the last update() compiled for, the Project is
    // compiled again for the new rate (so call it from the UI thread, not
    // while update() runs).
    void prepare(const AudioFormat& format) override;
    void process(const AudioBlock& block) noexcept EVENFLOW_REALTIME override;
    void release() noexcept override;

    // How many threads render the tracks, the audio thread included (RT-3):
    // 0, the default, is default_render_threads(), one per core less one.
    // Fewer than the threads started take effect from the next block, more
    // at the next prepare(), which starts them. The mix is the same sample
    // for sample with any number. UI thread.
    void set_render_threads(std::size_t threads);
    // The threads that render now (1 before prepare()). UI thread.
    [[nodiscard]] std::size_t render_threads() const noexcept;

    // Dropouts and CPU load (RT-4); a device reports its own xruns here too.
    [[nodiscard]] PerformanceMonitor& performance() noexcept { return performance_; }
    [[nodiscard]] const PerformanceMonitor& performance() const noexcept { return performance_; }

    // The transport, for the UI to send commands to and read the state of.
    [[nodiscard]] Transport& transport() noexcept { return transport_; }

    // The metronome (TR-7): its on/off, volume and output are set from any
    // thread. It follows the time signature of the Project last handed over
    // by update() (TR-5).
    [[nodiscard]] Metronome& metronome() noexcept { return metronome_; }

    // ---- UI thread ----------------------------------------------------------

    // Compiles `project` into a new render graph and hands it to the audio
    // thread, which plays it from the start of its next block (RT-2). A graph
    // handed over earlier and not yet taken is dropped. Allocates.
    void update(const Project& project);

    // The CV outputs: the output channels the user marked as CV, each with its
    // name and span (CV-1, CV-2). They are device settings, not the Project's
    // (PRJ-5): the Project's CV level devices name the output they send to
    // (CV-3), and the Project last handed over by update() is compiled again
    // for them. A CV output carries only CV: audio never reaches it (CV-1), and
    // an output nothing sends to sits at 0 V. Throws std::invalid_argument,
    // changing nothing, for one of Main's channels, a span that is not a
    // positive finite number of volts, an empty name, or a name or channel used
    // twice.
    void set_cv_outputs(std::vector<CvOutput> outputs);

    // The two outputs Main goes to (TRK-13): the first two until it is told
    // otherwise. They are a device setting too. Main moves between two blocks.
    // Throws std::invalid_argument, changing nothing, if both are the same
    // channel or one is a CV output.
    void set_main_outputs(const MainOutputs& main);
    [[nodiscard]] MainOutputs main_outputs() const noexcept
    {
        return main_outputs_.load(std::memory_order_relaxed);
    }

    // Both at once, so that each can take channels the other leaves. Throws as
    // the two above do, changing nothing.
    void set_outputs(const MainOutputs& main, std::vector<CvOutput> cv_outputs);

    // Holds the CV output `name` at the raw voltage `volts`, calibration not
    // applied, whatever the Project asks, for the calibration flow (CV-3); an
    // empty `volts` ends the hold. It takes effect once a Project has been
    // handed over by update(). Throws std::invalid_argument, changing nothing,
    // for a name that is not a CV output or a voltage that is not finite.
    void hold_cv_test_level(const std::string& name, std::optional<double> volts);

    // The MIDI output ports of the device, in the order of
    // AudioBlock::midi_outputs: each one's name, which a MIDI Track's output
    // names (TRK-12), and its Sync switch: a port that has it on sends clock
    // while the transport plays (SYNC-1, see midi_clock.hpp); and its timing offset
    // (SYNC-3). They are device
    // settings, not the Project's (PRJ-5), and the Project last handed over by
    // update() is compiled again for them. A
    // track whose port is not among them sends nothing. Throws
    // std::invalid_argument, changing nothing, for an empty name, a name used
    // twice or an offset beyond max_midi_offset_ms.
    void set_midi_outputs(std::vector<MidiOutputPort> ports);

    // The MIDI input ports of the device, in the order of
    // AudioBlock::midi_inputs: each one's name, which a MIDI Track's input may
    // name (TRK-10), its Track switch (SYNC-4): no track hears the notes of
    // a port that has it off; its timing offset (SYNC-3); and its Sync switch,
    // which makes it the clock source: the tempo is then its clock's
    // (SYNC-10), smoothed (SYNC-11, see clock_tempo.hpp), and the Project's until
    // enough clocks have come. They are device settings like the outputs, and
    // the Project last handed over by update() is compiled again for them. A
    // track whose port is not among them hears nothing. Throws
    // std::invalid_argument, changing nothing, for an empty name, a name used
    // twice, an offset beyond max_midi_offset_ms, more than one clock source or
    // more than max_midi_inputs ports.
    static constexpr std::size_t max_midi_inputs = 64;
    void set_midi_inputs(std::vector<MidiInputPort> ports);
    // Whether one of them is the clock source: Transport::state() then has the
    // tempo being played, and the Project's has no effect. UI thread.
    [[nodiscard]] bool follows_clock() const noexcept;

    // The track the user has selected, or none: the one a monitor on Auto is
    // heard on (TRK-11), from the next block on. UI thread; never allocates.
    void set_selected_track(std::optional<TrackId> track) noexcept;

    // Where the plugins are and how long a block waits for the Sandbox
    // (PLG-11). The Project last handed over by update() is compiled again
    // with them, loading what it can of the plugins that were missing. Until
    // it is called, every plugin is missing.
    void set_plugin_hosting(PluginHosting hosting);

    // Compiles the Project last handed over again if plugins finished loading
    // since (PLG-13), so the graph it hands over runs them; until then they play
    // as pass-throughs. Also if a plugin changed its latency, so that it is
    // compensated again (LAT-2), and if a Sandbox failed (crashed_plugins()). Call it regularly from the UI thread, as
    // reclaim() is (a timer): it costs next to nothing while neither happened.
    // Returns whether it handed over a graph. (update() takes both in too.)
    bool poll_plugins();

    // How late everything leaves the engine so that it leaves together, in
    // frames: what the chain of plugins with the most latency reports (LAT-1), or
    // how much earlier than the audio a MIDI output port is to send (SYNC-3) if
    // that is more, in the graph handed over last. The device's own latency comes on top (LAT-3).
    [[nodiscard]] std::size_t compensated_latency() const noexcept { return compensated_latency_; }

    // Waits, up to `timeout`, for every plugin still loading to finish, and
    // hands over the graph that runs them (poll_plugins()). Returns whether
    // none is loading any more. For a program that must have the plugins
    // before it renders, and for tests; the UI never calls it.
    bool wait_for_plugin_loads(std::chrono::milliseconds timeout);

    // Whether a device has been given to it: before that no plugin is loaded,
    // since none can be told its sample rate. UI thread.
    [[nodiscard]] bool prepared() const noexcept { return device_rate_ != 0; }

    // The devices of the Project last handed over that are still loading
    // (PLG-13): their place in the chain passes audio through until they are
    // ready.
    [[nodiscard]] std::vector<DeviceId> loading_plugins() const;

    // The process ids of the Sandboxes running the plugins of the Project last
    // handed over, each once (PLG-10): how many there are follows the mode in
    // the hosting, and a Sandbox none of them is in has ended or is ending.
    // Only plugins that finished loading count.
    [[nodiscard]] std::vector<std::int64_t> plugin_sandbox_processes() const;

    // The plugins of the Project last handed over that cannot play: not
    // installed, or would not load (PLG-50); not those still loading, nor those
    // that crashed. Empty before prepare(): nothing has been loaded yet. missing_plugin problems say the same when it
    // happens; this says whether it is still so.
    [[nodiscard]] std::vector<DeviceId> missing_plugins() const;

    // The plugins of the Project last handed over that crashed (PLG-12): every
    // one that was in a Sandbox that ended, or that missed its deadline again
    // and again (Sandbox::count_block()). Each plays silence until it is reloaded
    // or leaves the Project. poll_plugins() is what notices.
    [[nodiscard]] std::vector<DeviceId> crashed_plugins() const;

    // Loads crashed plugins again, each with its state file (PLG-12), and hands
    // over the Project with them, as update() does for a plugin added to it. One
    // that has not crashed is left as it is. Returns whether any is reloaded.
    bool reload_plugins(std::vector<PluginReload> plugins);

    // Where the plugins of the Project find their state files (PRJ-13): for
    // each, the first `<folder>/<device id>.bin` that exists, tried in order,
    // when it loads. Empty (the default): the `state` folder of the Project's
    // own folder. Applies to plugins that load from now on; a recovery copy's
    // state is read first from `autosave/state` (PRJ-22).
    void set_plugin_state_folders(std::vector<std::filesystem::path> folders);

    // The next update() is for a different Project: the plugins of the last are
    // let go, and each plugin of the new one loads afresh, with its own state.
    // (Without it, an instance of the same plugin under the same device id
    // would carry on into the new Project.)
    void forget_plugins();

    // The state of the plugin of `device`, as it is now, for a Save (PRJ-13):
    // the plugin's own opaque bytes, with the values the user set
    // of the parameters that modulation moves by their value. Empty if there is none to give: the device
    // is missing or still loading, its state was refused when it loaded (what
    // is on disk is then left alone), the plugin has no state, or the Sandbox
    // does not answer (then plugin_state_failures() names it). A round trip to
    // the Sandbox: UI thread only, never the audio thread. A parameter value
    // just set shows once the plugin has run the block it went with.
    [[nodiscard]] std::optional<std::string> plugin_state(DeviceId device);

    // The devices whose state plugin_state() could not get from the Sandbox
    // since the last call, once each.
    [[nodiscard]] std::vector<DeviceId> take_plugin_state_failures();

    // Plugins that loaded but whose state file could not be read, or that
    // refused it (PRJ-13): each is at its defaults, and the UI says so, as it
    // does for a missing plugin.
    [[nodiscard]] std::vector<DeviceId> plugins_with_refused_state() const;

    // The parameters the plugin of `device` publishes, hidden and read-only
    // ones included, with their current values (PLG-20); empty if the device is
    // not a plugin of the Project last handed over by update(), or is missing,
    // or the Sandbox does not answer. A round trip to the Sandbox, so a UI-thread
    // call that never comes from the audio thread. A value just set shows once
    // the plugin has run the block it went with.
    [[nodiscard]] std::vector<PluginParameter> plugin_parameters(DeviceId device);

    // Sets the plain value of a parameter of the plugin of `device` (PLG-20),
    // in the plugin's own range. It reaches the plugin as a parameter event on
    // the first frame of the next block it runs (PLG-23). Never blocks or
    // allocates. Several values for one parameter before a block are sent as the
    // last. False, doing nothing, if the device has no plugin loaded, or the
    // plugin no such parameter.
    bool set_plugin_parameter(DeviceId device, std::uint32_t parameter, double value) noexcept;
    // Takes over the values the plugins gave their own parameters, as when the
    // user moves a control in a plugin's editor (PLG-22), and returns what the
    // plugins did since the last call, in the order each did it: gestures and the
    // values that were news. Call it regularly; it does not wait for a Sandbox.
    [[nodiscard]] std::vector<DevicePluginEdit> take_plugin_edits();
    // One of them as the engine knows it, its value the one last set, here or (as
    // of take_plugin_edits()) in the plugin's editor; none if the device has no
    // plugin loaded, or the plugin no such parameter. Does not ask the Sandbox.
    [[nodiscard]] std::optional<PluginParameter>
    plugin_parameter(DeviceId device, std::uint32_t parameter) const;

    // Opens the editor of the plugin of `device` in a floating window titled
    // `title`, or brings the one it has to the front (PLG-30). `owner` is as in
    // Sandbox::open_editor(). It waits for the plugin, so UI thread only. Throws
    // SandboxError, saying why: the plugin has no editor, or none is loaded.
    void open_plugin_editor(DeviceId device, const std::string& title, std::uint64_t owner = 0);
    // Closes it, or gives it another title; nothing without one. Throw SandboxError
    // if the Sandbox does not answer.
    void close_plugin_editor(DeviceId device);
    void title_plugin_editor(DeviceId device, const std::string& title);
    // The plugins with their editor open, shown or hidden, and which it is. The user
    // may close one at any time. Neither waits for a Sandbox.
    [[nodiscard]] std::vector<DeviceId> plugin_editors() const;
    [[nodiscard]] PluginEditorState plugin_editor_state(DeviceId device) const;
    // Shows all of those, or hides them for later. Throws SandboxError as above.
    void show_plugin_editors(bool show);

    // Whether the CV output on `channel` is asked for a voltage beyond what it
    // can produce, as of the Project in play (CV-4): the UI shows it. A
    // problem of kind cv_clipping, its subject the channel, is posted when an
    // output starts to clip.
    [[nodiscard]] bool cv_clipping(std::uint32_t channel) const noexcept;
    // The same for the CV output a CV level device sends to, with everything
    // else that goes there. False for a device that sends to none there is.
    [[nodiscard]] bool cv_level_clipping(DeviceId device) const noexcept;

    // Hands the mixer's settings in `project` (each track's volume, pan, mute
    // and solo, its Sends, and Main's volume) to the audio thread without compiling
    // a new graph, for a fader move (MIX-1..4, MIX-7). Cheap, and never allocates,
    // unless a Send is turned up from -inf: one that was there is not in the graph
    // (SEND-7), so that compiles one after all.
    // Only changes to tracks the engine already has take effect; a track added
    // since needs update(), which carries the mixer settings too.
    void update_mixer(const Project& project);

    // Launches `clip` on `track`, replacing the clip the track was playing
    // (GRID-2, GRID-3). Counted from the start of the next block, it takes
    // effect on the next boundary of the clip's launch quantization, or of
    // the Project's if the clip follows it (TR-11, TR-12); until then it is
    // pending (playback()), and a later launch or stop on the track replaces
    // it (GRID-5). Transport Stop drops it. A launch while the transport is
    // stopped starts it (TR-3); the boundary is counted from where it
    // stands. Ignored if the track, as last handed over by update(), does
    // not hold the clip. Returns false if too many commands are already
    // waiting (nothing is sent).
    bool launch_clip(TrackId track, ClipId clip) noexcept;

    // Launches Scene `scene` (GRID-10): every clip in its row, and a stop for
    // every track whose Slot in it is empty. The
    // whole Scene is one command, applied in one block, and every launch and
    // stop waits for the same boundary, the next one of the Project's global
    // launch quantization (a clip's own quantization is not used, so that the
    // clips start on the same sample, GRID-11); with none, they start at
    // once. A clip that is inactive (AUD-46) is not launched and leaves its
    // track as it is, as when launched alone. Like
    // launch_clip(), it starts a stopped transport and replaces pending
    // launches and stops on the tracks it touches. Ignored if the Scene, as
    // last handed over by update(), does not exist. Returns false if too
    // many commands are waiting (nothing is sent).
    bool launch_scene(SceneId scene) noexcept;

    // The same for the tracks in the Group `group`, and in the Groups in it, and
    // no others (GRP-6). Ignored if there is no such Group.
    bool launch_group(TrackId group, SceneId scene) noexcept;

    // Stops the clip `track` is playing at the next boundary of the
    // Project's launch quantization (GRID-3), in place of a pending launch; a
    // Group's tracks all at once (GRP-6).
    // Returns false if too many commands are waiting.
    bool stop_track(TrackId track) noexcept;

    // Plays `pitch` at `velocity` on the MIDI Track `track` for preview_seconds
    // (MID-28), through the track's Instrument or out of its MIDI output
    // port, as the track's clips would, but whether or not the transport runs
    // and alongside any clip that plays. It starts on the first frame of the
    // next block and always ends: when its time is up, at once if the
    // track's output changes or the track is removed, and when the engine is
    // released. Asking again for a pitch that sounds ends it and starts it
    // again. A velocity above 127 is held to it. Ignored, on the audio thread,
    // if the track as last handed over by update() is not a MIDI Track.
    // UI thread, one thread at a time, like launch_clip(); never allocates.
    // Returns false, sending nothing, for a pitch above 127, a velocity of 0,
    // or if too many previews are already waiting.
    bool preview_note(TrackId track, std::uint8_t pitch, std::uint8_t velocity) noexcept;

    // Bends the pitch of the MIDI Track `track`'s pitch and gate device by
    // `bend` of its bend range, from -1 to +1 (CV-12; 0 is no bend), from the
    // first frame of the next block until the next call. A value beyond the
    // range is held to it. The bend stays through edits that keep the device
    // (RT-2) and is not saved in the Project. Ignored, on the audio thread, if
    // the track as last handed over by update() has no such device. UI thread,
    // one thread at a time, like launch_clip(); never allocates. Returns
    // false, sending nothing, for a bend that is not a number or if too many
    // are already waiting.
    bool set_pitch_bend(TrackId track, double bend) noexcept;

    // Starts the cycle of a free-running LFO again from its Phase (LFO-8), at the
    // first frame of the next block. Ignored, on the audio thread, for one that is
    // synced or held, or is not in the Project as last handed over by update(). UI
    // thread, one thread at a time, like launch_clip(); never allocates. Returns
    // false, sending nothing, if too many are already waiting.
    bool retrigger_lfo(ModulatorId lfo) noexcept;

    // Frees the graphs the audio thread has finished with, and with them the
    // audio of clips no longer in the Project. update() calls it too; call it
    // regularly, as from a UI timer, so memory is not held after edits.
    void reclaim() noexcept;

    // What `track` is playing, as of the last block. For a MIDI Track, the
    // position is in ticks from the clip's start.
    [[nodiscard]] TrackPlayback playback(TrackId track) const noexcept;

    // The meters (MIX-5). A track's level is of what it adds to Main, after its
    // strip's volume, pan, mute and solo; Main's is after Main's volume,
    // metronome included when it goes to Main. Peaks are the highest sample
    // since the previous call for the same meter, so none is missed whatever
    // the poll rate; RMS is over the last 300 ms (see level_meter.hpp). Linear,
    // 1.0 is 0 dBFS; nothing is limited, so a level above it reads true
    // (SIG-2). An unknown track reads silence. Call from the UI thread, one
    // thread at a time; the audio thread never waits for it.
    [[nodiscard]] LevelReading track_level(TrackId track) noexcept;
    [[nodiscard]] LevelReading main_level() noexcept { return main_level_.read(); }

    // A track's volume as its Offsets move it (MOD-6), in dB at the last frame
    // rendered: published by the audio thread once a block, like the meters.
    // None for a track whose volume is not modulated, or not yet rendered.
    // Call from the UI thread.
    [[nodiscard]] std::optional<double> modulated_volume_db(TrackId track) noexcept;
    // The same for a track's pan (MIX-6), from -1 to +1, and for its mute.
    [[nodiscard]] std::optional<double> modulated_pan(TrackId track) noexcept;
    [[nodiscard]] std::optional<bool> modulated_mute(TrackId track) noexcept;
    // And for the level of its Send to `to`, in dB.
    [[nodiscard]] std::optional<double> modulated_send_db(TrackId track, TrackId to) noexcept;
    // The same for the level of a CV level device, in volts; none too for a
    // device that sends to no CV output there is.
    [[nodiscard]] std::optional<double> modulated_cv_level(DeviceId device) noexcept;
    // The same for an Offset's strength (MOD-7), from -1 to +1.
    [[nodiscard]] std::optional<double> modulated_strength(AmountId amount) noexcept;
    // The same for a plugin parameter (PLG-20), in the plugin's own range.
    [[nodiscard]] std::optional<double> modulated_parameter(DeviceId device,
                                                            std::uint32_t parameter) noexcept;
    // The same for a setting of an effect that comes with Evenflow (FX-2), in the
    // unit the setting is in.
    [[nodiscard]] std::optional<double>
    modulated_effect_setting(const EffectSettingDestination& setting) noexcept;
    // The same for what is added to the pitch of a voice of a pitch and gate device
    // (CV-17), in semitones. Voices are counted from 0.
    [[nodiscard]] std::optional<double> modulated_voice_pitch(DeviceId device,
                                                              std::size_t voice) noexcept;

    // Problems that need the user (UI-22), oldest first. Only the audio thread
    // posts them; call this from one consumer thread only, normally the UI.
    [[nodiscard]] std::optional<Problem> pop_problem() noexcept { return problems_.try_pop(); }

    // How many problems were lost because the UI had not drained the queue.
    [[nodiscard]] std::uint64_t dropped_problems() const noexcept
    {
        return dropped_problems_.load(std::memory_order_relaxed);
    }

    // Asks the audio thread to post one ProblemKind::test problem, to check the
    // path from the engine to the status area. Any thread, real-time safe.
    void request_test_problem() noexcept
    {
        test_problem_requested_.store(true, std::memory_order_release);
    }

private:
    // UI thread. Compiles `project` for the device rate and hands it over.
    void compile(const Project& project);
    // UI thread. The audio a clip holding `audio` plays at the device rate.
    std::shared_ptr<const AudioData> at_device_rate(const std::shared_ptr<const AudioData>& audio);
    // Converts the audio of every clip that at_device_rate() will be asked for and
    // has no copy of, several at a time: a Project may open with hundreds.
    void convert_clips(const Project& project);
    // The stretchers for `track`'s clips in High quality (AUD-30).
    std::shared_ptr<StretcherPool> stretchers_for(TrackId track, const PitchSetting& pitch);

    // Audio thread only.
    void process_block(const AudioBlock& block) noexcept EVENFLOW_REALTIME;
    // Once for each block: the clock source `graph` has, after it took in the block,
    // or null (SYNC-10).
    [[nodiscard]] const IncomingClock* follow_clock(const AudioBlock& block,
                                                    const RenderGraph* graph) noexcept
        EVENFLOW_REALTIME;
    void post_problem(const Problem& problem) noexcept EVENFLOW_REALTIME;
    void apply_commands(const TransportBlock& transport) noexcept EVENFLOW_REALTIME;
    void apply_previews() noexcept EVENFLOW_REALTIME;
    void apply_bends() noexcept EVENFLOW_REALTIME;
    void apply_retriggers() noexcept EVENFLOW_REALTIME;
    void apply(const ClipCommand& command, const TransportBlock& transport) noexcept
        EVENFLOW_REALTIME;
    // `first`: where in the device block the frames begin.
    void render(const TransportBlock& transport, std::size_t first, std::size_t frames) noexcept
        EVENFLOW_REALTIME;
    // Makes the routes between the tracks of all the graphs that sound, unless they
    // are still as they were (mix_routes.hpp).
    void route_mix() noexcept EVENFLOW_REALTIME;
    // Counts the `frames` frames for every Sandbox that had work in them, and
    // posts the ones that missed them.
    void report_sandboxes(std::size_t frames) noexcept EVENFLOW_REALTIME;

    static constexpr std::size_t problem_capacity = 256;
    static constexpr std::size_t command_capacity = 256;
    static constexpr std::size_t preview_capacity = 64;
    static constexpr std::size_t bend_capacity = 256;
    static constexpr std::size_t retrigger_capacity = 64;

    Transport transport_;
    Metronome metronome_;
    PerformanceMonitor performance_;
    SpscQueue<Problem, problem_capacity> problems_;
    std::atomic<std::uint64_t> dropped_problems_{0};
    std::atomic<bool> test_problem_requested_{false};
    // The selected track's id, or 0, which no track has.
    std::atomic<std::uint64_t> selected_track_{0};
    std::atomic<MainOutputs> main_outputs_{};
    static_assert(std::atomic<MainOutputs>::is_always_lock_free);
    // Set by release(): until the next prepare(), every output reads 0 (CV-7).
    std::atomic<bool> released_{false};
    // Audio thread (and prepare()): the notes were ended after release().
    bool midi_silenced_ = false;

    // UI thread to audio thread.
    SpscQueue<ClipCommand, command_capacity> commands_;
    SpscQueue<PreviewCommand, preview_capacity> previews_;
    SpscQueue<BendCommand, bend_capacity> bends_;
    SpscQueue<ModulatorId, retrigger_capacity> retriggers_;

    // UI thread only: what update() last compiled, to compile it again if the
    // device's rate changes, and the converted audio made for it.
    struct Converted {
        std::shared_ptr<const AudioData> source; // keeps the key's address unique
        std::shared_ptr<const AudioData> audio;
        bool used = false;
    };
    std::optional<Project> compiled_project_;
    std::vector<CvOutput> cv_outputs_;
    std::vector<MidiOutputPort> midi_outputs_;
    std::vector<MidiInputPort> midi_inputs_;
    std::uint32_t device_rate_ = 0; // 0 until prepare()
    std::vector<Converted> converted_;
    // Each track's stretchers for each pitch setting its clips in High quality
    // have (AUD-43), made when first asked for and kept while a clip uses them,
    // so that every graph gives a playing voice the same ones; made again for a
    // new device rate.
    struct Stretchers {
        TrackId track{};
        std::shared_ptr<StretcherPool> pool;
        bool used = false; // asked for since the compile began
    };
    std::vector<Stretchers> stretchers_;
    PluginHost plugins_;
    // Set by set_plugin_state_folders(); empty: the Project's own.
    std::vector<std::filesystem::path> plugin_state_folders_;
    std::vector<DeviceId> plugin_state_failures_;
    // The longest wait for the Sandbox in a block, in nanoseconds; -1 for half
    // the block (PluginHosting::wait).
    std::atomic<std::int64_t> plugin_wait_{-1};

    std::size_t compensated_latency_ = 0; // UI thread

    // What update() compiled, on its way to the audio thread, playing, and on its
    // way back.
    GraphsInPlay<RenderGraph> graphs_;
    // How many stages the tracks render in (mix_routes.hpp).
    std::size_t mix_stages_ = 0;

    // Audio thread only (and prepare(), while no block is processed).
    // Launches that arrived in a block where the transport was stopped, kept
    // for one block: the transport's play sent with them may come one block
    // later (see launch_clip()).
    std::array<ClipCommand, command_capacity> deferred_{};
    std::size_t deferred_count_ = 0;
    std::size_t fade_frames_ = 1;
    // Audio thread (and prepare()): how long a previewed note lasts, in frames.
    std::uint32_t preview_frames_ = 1;
    double seconds_per_frame_ = 0.0;
    // Audio thread: the Sandboxes with work in the device block being rendered.
    // Audio thread only once prepared: what came in on the MIDI input ports.
    std::unique_ptr<LiveMidi> live_midi_;
    // Audio thread only once prepared: what each MIDI output port is still to
    // send, held back until the audio of the same time leaves (LAT-1).
    std::vector<MidiDelay> midi_delays_;
    std::vector<MidiClock> midi_clocks_;
    // Audio thread only once prepared: the clock source (SYNC-10). Its index, if
    // there is one; the tempo of its clock; and the frames since prepare().
    std::optional<std::size_t> clock_source_;
    IncomingClock incoming_clock_;
    // Its messages in the block, as late as the port's offset makes them (SYNC-3).
    MidiBuffer clock_messages_;
    MidiDelay clock_delay_;
    std::unique_ptr<BlockSandboxes> block_sandboxes_;
    // Audio thread: the ticks one frame lasts at the tempo of the block being
    // rendered.
    double ticks_per_frame_ = 0.0;
    std::vector<double> left_;
    std::vector<double> right_;
    std::size_t ramp_frames_ = 1;
    std::vector<double> click_; // the metronome, mono
    // The threads the tracks render on (RT-3), started by prepare(); the
    // count asked for by set_render_threads() (0: the default).
    std::unique_ptr<WorkerPool> pool_;
    std::size_t render_threads_ = 0;
    std::size_t meter_slot_frames_ = 1;
    LevelMeter main_meter_; // Main after its volume (MIX-5, MIX-7)
    PublishedLevel main_level_;
};

} // namespace evenflow::engine
