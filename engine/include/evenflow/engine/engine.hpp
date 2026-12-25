// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/answer_test.hpp>
#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/clearing.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/cv_clock.hpp>
#include <evenflow/engine/outboard.hpp>
#include <evenflow/engine/graphs_in_play.hpp>
#include <evenflow/engine/held_back.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/input_meters.hpp>
#include <evenflow/engine/level_meter.hpp>
#include <evenflow/engine/main_outputs.hpp>
#include <evenflow/engine/metronome.hpp>
#include <evenflow/engine/midi_clock.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_delay.hpp>
#include <evenflow/engine/midi_ports.hpp>
#include <evenflow/engine/oscillator_link.hpp>
#include <evenflow/engine/performance_monitor.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/problem.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/scope_feed.hpp>
#include <evenflow/engine/recording.hpp>
#include <evenflow/engine/round_trip_test.hpp>
#include <evenflow/engine/slot_recording.hpp>
#include <evenflow/engine/sound_recorder.hpp>
#include <evenflow/engine/spsc_queue.hpp>
#include <evenflow/engine/transport.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::engine {

class RenderGraph;
class LiveMidi;
class ScenePlayer;
class BlockRenderer;
class StretcherPool;
class SoundMemory;
class SoundTakes;
struct SoundTake;
struct HeldStart;
struct PitchSetting;
struct TrackNode;
struct SceneNode;
struct InputChannels;
struct TakenIn;

// A launch or stop on its way from the UI thread to the audio thread (used
// inside Engine).
struct ClipCommand {
    enum class Kind : std::uint8_t {
        launch,
        launch_from,
        nudge,
        press,
        release,
        stop,
        stop_all,
        cancel,
        cancel_all,
        cancel_scene,
        launch_scene,
        launch_group,
        go_back,
        go_back_all,
        end_recordings,
    };
    Kind kind = Kind::launch;
    TrackId track{};
    ClipId clip{};
    SceneId scene{}; // for the Scene ones and launch_group, whose `track` is the Group
    double place = 0.0; // for launch_from
    int steps = 0;      // for nudge
    std::uint32_t group = 0; // for end_recordings
};

// What a Scene that started has set (GRID-45).
struct SceneChange {
    std::optional<Tempo> tempo{};
    std::optional<TimeSignature> time_signature{};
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
    // (GRID-5), or by a Next Action within the next bar (NEXT-7).
    std::optional<ClipId> pending;
    // How long it is until that one starts, and until a stop that waits, if any (UI-70).
    // Nothing until the transport has begun to run.
    std::optional<Tick> pending_left;
    std::optional<Tick> stop_left;
    // How long it is until the Next Action of the clip playing is due, if it has one
    // (UI-35).
    std::optional<Tick> next_left;
    // Whether the track is with the Grid rather than with its Timeline (GRID-60), and how long
    // it is until it goes back to that, if it waits to (GRID-63).
    bool with_grid = false;
    std::optional<Tick> back_left;
};

// The Retrigger control, pressed or let go (Engine::retrigger()).
struct HandPress {
    ModulatorId modulator{};
    bool held = true;
};

// A control that a hand has taken over from the Range mapping that drives it (MOD-24).
struct HeldControl {
    ModulationDestination destination{};
    double value = 0.0; // of the control, in the Destination's own units
    // Nothing else drives it: it is held for the recording (REC-4), and then for as long as it
    // is not released.
    bool alone = false;

    friend bool operator==(const HeldControl&, const HeldControl&) = default;
};
// One taken over, moved on or, if not `holds`, given back (Engine::take_over()).
struct HandMove {
    HeldControl control{};
    bool holds = true;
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
// loaded by update() from the plugins PluginHost::set_hosting() names: one shared
// Sandbox, one for each vendor, or one for each plugin, as the hosting says
// (plus the plugins it sets to run alone). Each block the tracks with plugins
// hand their audio, or the notes for their Instrument on their frames with
// note ids (PLG-24), to their Sandboxes, which process every chain while the
// engine waits, and their sound in the mix is what comes back: no latency is
// added. Every Sandbox with work is handed its block before any is waited for,
// so they run at once, and all waits end by one deadline for the block. A chain
// of plugins across Sandboxes runs in the block too, in rounds: one round trip
// for each run of consecutive plugins in one Sandbox (see chain.hpp). The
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
    // Plays what this Device listens to in place of its output (SIDE-4), until the next
    // call; DeviceId{} for none. It is no part of the Project. UI thread.
    void listen_to_sidechain(DeviceId device) noexcept;
    [[nodiscard]] DeviceId sidechain_listened_to() const noexcept { return listened_; }
    // Plays just the part of the sound that this band of a parametric EQ works on
    // (PEQ-8), until the next call; none, or DeviceId{}, for the whole sound again. It
    // is no part of the Project. UI thread.
    void listen_to_band(DeviceId device, std::optional<std::size_t> band) noexcept;
    // Whether what this Device listens to comes one audio block late, as it closes a loop
    // (SIDE-5), in the render graph that plays. UI thread.
    [[nodiscard]] bool sidechain_is_late(DeviceId device) const noexcept;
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
    [[nodiscard]] const Metronome& metronome() const noexcept { return metronome_; }

    // ---- UI thread ----------------------------------------------------------

    // Compiles `project` into a new render graph and hands it to the audio
    // thread, which plays it from the start of its next block (RT-2). A graph
    // handed over earlier and not yet taken is dropped. The Transport takes the first tempo and
    // the time signature, where they have changed. Allocates.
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
    [[nodiscard]] const std::vector<CvOutput>& cv_outputs() const noexcept { return cv_outputs_; }

    // The two outputs Main goes to (TRK-13): the first two until set_outputs() says
    // otherwise.
    [[nodiscard]] MainOutputs main_outputs() const noexcept
    {
        return main_outputs_.load(std::memory_order_relaxed);
    }

    // Both at once, so that each can take channels the other leaves, and the
    // hardware outputs that tracks may go to (TRK-20): the Project last handed over
    // by update() is compiled again for them. A hardware output may share Main's
    // channels, which then carry both (TRK-21). set_cv_outputs() keeps the others
    // given here. Throws as it does, changing nothing, if Main's two are the same
    // channel or one is a CV output, and for a hardware output without a name, of a
    // CV output's channel, or of the same channel twice, and for a name or a channel
    // two of them use.
    void set_outputs(const MainOutputs& main, std::vector<CvOutput> cv_outputs,
                     std::vector<HardwareOutput> hardware = {});
    [[nodiscard]] const std::vector<HardwareOutput>& hardware_outputs() const noexcept
    {
        return hardware_outputs_;
    }
    // The hardware inputs that Audio Tracks may take in (TRK-31): the Project last handed
    // over by update() is compiled again for them. A track whose input is not among them
    // hears nothing of it (TRK-32). Throws std::invalid_argument, changing nothing, for one
    // without a name, and for a name or a channel two of them use.
    // With them the Hardware CV ins (CV-36), which are for the modules of the Project that name
    // them. They have channels of their own; their spans and calibrations are as with
    // set_cv_outputs().
    // The transport follows `clock`, whatever the MIDI ports say, if the input it names is there
    // (SYNC-17). Throws likewise if its pulses are not among the choices or its offset is beyond
    // max_midi_offset_ms.
    void set_hardware_inputs(std::vector<HardwareInput> inputs, std::vector<CvInput> cv = {},
                             std::optional<CvClockSource> clock = {});
    [[nodiscard]] const std::vector<CvInput>& cv_inputs() const noexcept { return cv_inputs_; }
    [[nodiscard]] const std::vector<MidiOutputPort>& midi_outputs() const noexcept
    {
        return midi_outputs_;
    }
    [[nodiscard]] const std::vector<HardwareInput>& hardware_inputs() const noexcept
    {
        return hardware_inputs_;
    }
    // The gear that is cabled to the device (LAT-9). The Project last handed over by update() is
    // compiled again for them. Throws std::invalid_argument, changing nothing, as
    // check_outboards() does.
    static constexpr double max_trip_seconds = 2.0;
    void set_outboards(std::vector<Outboard> outboards);
    [[nodiscard]] const std::vector<Outboard>& outboards() const noexcept { return outboards_; }
    // Whether what goes to it leaves early: it is in time, and a track takes in one of its
    // inputs that is heard, or records it (LAT-11).
    [[nodiscard]] bool leaves_early(const Outboard& outboard) const;
    // The levels of the device's input channels (IO-8), whatever takes them.
    [[nodiscard]] InputMeters& input_meters() noexcept { return input_meters_; }

    // Sends a test sound from an output channel of the device to an input channel joined to
    // it by a cable, to measure how long it takes (LAT-7): round_trip_test() has what comes
    // of it. No track hears that input meanwhile. False, doing nothing, while the transport
    // plays or a test runs, for a CV output, and for a channel the device does not have.
    bool begin_round_trip_test(std::uint32_t output, std::uint32_t input);
    [[nodiscard]] RoundTripTest& round_trip_test() noexcept { return round_trip_test_; }

    // Plays one short note at pitch 60 on a MIDI Track, as preview_note() does, and listens to
    // a hardware input, by name, for the gear's answer (HWD-8): answer_test() has what comes of
    // it. False, doing nothing, while the transport plays or a test runs, and without such an
    // input.
    bool begin_answer_test(TrackId track, const std::string& input);
    // The same with a click on a hardware output, by name, for a Hardware Effect.
    bool begin_click_test(const std::string& output, const std::string& input);
    [[nodiscard]] AnswerTest& answer_test() noexcept { return answer_test_; }

    // Takes these CV outputs, by name, from the graph for the tuner, and hears the input
    // channel (TUN-3, TUN-13): oscillator_link() plays them, in that order. False, doing
    // nothing, while it runs already or no device does, and for an output or an input there
    // is not.
    bool begin_oscillator_link(const std::vector<std::string>& outputs, std::uint32_t input);
    [[nodiscard]] OscillatorLink& oscillator_link() noexcept { return oscillator_link_; }

    // ---- Arming (TRK-37) ----------------------------------------------------
    // A state of the engine, not of the Project: it is not saved and no undo step
    // (TRK-38). UI thread; heard from the next block on.

    // Whether the track of the Project last handed over by update() can be armed: a MIDI
    // Track, or an Audio Track with an input that is there (TRK-32).
    [[nodiscard]] bool can_arm(TrackId track) const;
    // Arms the track, or disarms it, and leaves the others as they are. Throws
    // std::invalid_argument to arm one that cannot be.
    void arm(TrackId track, bool armed);
    void disarm_all();
    // A track stays armed while its hardware input is missing, though it cannot be recorded:
    // can_arm() is then false. One that goes, or has no input any more, is disarmed.
    [[nodiscard]] const std::vector<TrackId>& armed_tracks() const noexcept { return armed_; }
    [[nodiscard]] bool is_armed(TrackId track) const noexcept;

    // What a track sends on, after its volume, pan and Mute, or Main puts out, on two channels of the device that
    // nothing else goes to, whether or not it is in a Group (EXP-4). It adds to what is there.
    struct TrackOutput {
        TrackId track{};
        std::uint32_t left = 0;
        std::uint32_t right = 0;
        // What its chain puts out instead, before the volume, pan and Mute (TED-9).
        bool before_strip = false;
    };
    // Before prepare(), for an export.
    void set_track_outputs(std::vector<TrackOutput> outputs) { track_outputs_ = std::move(outputs); }
    // How many frames late that comes, for what is compensated for; as update() left it.
    [[nodiscard]] std::size_t output_latency(TrackId track) const;
    // What an engine must have to play on a device in another's place, as that has it: all but
    // the metronome, the MIDI inputs and a clock to follow. Empty format: it has no device.
    struct DeviceSetup {
        AudioFormat format{.sample_rate = 0.0};
        MainOutputs main{};
        std::vector<CvOutput> cv_outputs{};
        std::vector<HardwareOutput> hardware_outputs{};
        std::vector<HardwareInput> hardware_inputs{};
        std::vector<CvInput> cv_inputs{};
        std::vector<MidiOutputPort> midi_outputs{};
        std::vector<Outboard> outboards{};
        std::size_t render_threads = 0;
    };
    [[nodiscard]] DeviceSetup device_setup() const;
    // Before prepare().
    void take_setup(const DeviceSetup& setup);
    // Compiles the Project so that nothing but the plugins goes on from what played before:
    // the next block is as the first of a new engine, but that the sound of the clips has been
    // read from the disk. Before play(), for an export.
    void update_anew(const Project& project);

    // Has `guest` play on the device in place of this engine from the next block on, for an
    // export in real time (EXP-18), until take_device_back() or until the device stops: then it
    // is not lent any more. `guest` is prepared by who lends, for device_setup().format or more
    // outputs than that. Any thread but the audio thread.
    void lend_device(AudioCallback& guest) noexcept
    {
        guest_.store(&guest, std::memory_order_seq_cst);
    }
    // No block of the guest's runs any more when it returns.
    void take_device_back() noexcept;
    [[nodiscard]] bool device_is_lent() const noexcept
    {
        return guest_.load(std::memory_order_acquire) != nullptr;
    }
    // Rises whenever the device begins or stops. Any thread.
    [[nodiscard]] std::uint64_t device_runs() const noexcept
    {
        return device_runs_.load(std::memory_order_acquire);
    }
    // Whether sound that has yet to come from the disk is waited for in a block. While none runs.
    void wait_for_disk(bool waits) noexcept { waits_for_disk_ = waits; }
    // How many frames the device has asked for in all. Any thread.
    [[nodiscard]] std::uint64_t device_frames() const noexcept
    {
        return told_until_.load(std::memory_order_acquire);
    }

    // The transport stops by itself where it comes to this tick, on the sample. Before
    // prepare(), for an export.
    void stop_at(Tick tick) noexcept { stop_at_ = tick; }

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
    // Whether any of them sends clock while the transport plays.
    [[nodiscard]] bool sends_clock() const noexcept;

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
    // Whether one of them, or the modular, is the clock source: Transport::state() then has the
    // tempo being played, and the Project's has no effect. UI thread.
    [[nodiscard]] bool follows_clock() const noexcept;

    // The track the user has selected, or none: the one a monitor on Auto is
    // heard on (TRK-11), from the next block on. UI thread; never allocates. What waits for
    // other tracks no longer waits there from the next poll_plugins() on (LAT-8).
    void set_selected_track(std::optional<TrackId> track) noexcept;

    // The plugins of the Project last handed over by update(): where they are
    // found and what they load from, their parameters, editors and state. Until
    // PluginHost::set_hosting() is called, every plugin is missing. What changes
    // there is played from the next poll_plugins(). UI thread.
    [[nodiscard]] PluginHost& plugins() noexcept { return plugins_; }
    [[nodiscard]] const PluginHost& plugins() const noexcept { return plugins_; }

    // Compiles the Project last handed over again if its plugins changed since:
    // one finished loading (PLG-13; until then it plays as a pass-through),
    // reports another latency, which is compensated again (LAT-2), or crashed
    // (PluginHost::crashed()); or the hosting was set, or a reload asked for. Call
    // it regularly from the UI thread, as reclaim() is (a timer): it costs next
    // to nothing while none of that happened. Returns whether it handed over a
    // graph. (update() takes it all in too.)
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
    // The rate prepare() was given, in samples a second: 0 before. UI thread.
    [[nodiscard]] std::uint32_t device_rate() const noexcept { return device_rate_; }

    // Whether the CV output on `channel` is asked for a voltage beyond what it
    // can produce, as of the Project in play (CV-4): the UI shows it. A
    // problem of kind cv_clipping, its subject the channel, is posted when an
    // output starts to clip.
    [[nodiscard]] bool cv_clipping(std::uint32_t channel) const noexcept;
    // The voltage at the CV output on `channel` as of the last block, with its
    // calibration (CV-3), for the UI (UI-59). None where there is no CV output, or
    // before anything plays.
    [[nodiscard]] std::optional<double> cv_volts(std::uint32_t channel) const noexcept;
    // The same as cv_clipping() for the CV output a CV level device sends to, with everything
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
    // Gives the Transport the tempo the Project has at first, and compiles nothing: for when
    // only that has changed, or what was heard is to go back to it. update() does the same
    // when it has changed since the engine was last given one.
    void update_tempo(const Project& project) noexcept;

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

    // The launch control of the clip's own Slot goes down, and up again: what they do
    // is up to the clip's launch mode (GRID-30 to 34), on the boundaries that
    // launch_clip() would wait for. Pressing starts a stopped transport. Both return
    // false as launch_clip() does.
    bool press_clip(TrackId track, ClipId clip) noexcept;
    bool release_clip(TrackId track, ClipId clip) noexcept;

    // Launches Scene `scene` (GRID-10): every clip in its row, and a stop for
    // every track whose Slot in it is empty and has its stop mark (GRID-40). The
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

    // The same for every track (GRID-42). The transport runs on.
    bool stop_all() noexcept;

    // Brings a track, or the tracks of a Group, back from the Grid to the Timeline, or without
    // one all of them, on the next boundary of the Project's launch quantization, or at once
    // while the transport is stopped (GRID-63). A launch or a stop takes a track to the Grid.
    // Until it happens it waits as a launch does, and is dropped as one. Returns false as
    // launch_clip() does.
    bool back_to_timeline(std::optional<TrackId> track = std::nullopt) noexcept;

    // Silences everything at once (TR-14): the transport stops where it is, clips, notes and
    // launches end, and once what sounds has faded out, in a few milliseconds, all effects
    // and plugins are emptied. Gates and clocks go to 0 V and pitches stay. Every MIDI
    // output is told to end its notes and sounds. Changes nothing in the Project.
    void stop_all_sound() noexcept { silence_requested_.store(true, std::memory_order_release); }
    // While it rests, as an export runs (EXP-12), the transport stays stopped, whatever asks it
    // to play, nothing that comes in is heard, and the outputs are silent. CV outputs do what
    // they do while the transport is stopped (EXP-15).
    void set_resting(bool rests) noexcept
    {
        if (rests) {
            stop_all_sound(); // and no note is left on that is let go meanwhile
        }
        rests_.store(rests, std::memory_order_relaxed);
    }
    // The device's longest block; 512 before prepare().
    [[nodiscard]] std::uint32_t device_block_frames() const noexcept
    {
        return prepared() ? static_cast<std::uint32_t>(device_block_frames_) : 512;
    }

    // Empties the effects and plugins of one track, Group or Return, or of `main_track`
    // (SIG-6): its sound fades out and in again, in a few milliseconds each, and its clip
    // plays on. No other track changes. Returns false if too many commands are waiting.
    bool clear_sound(TrackId track) noexcept { return clears_.try_push(Clear{track, {}}); }
    // The same for one Device of its chain alone (UI-104), in a Stack or not: the others keep
    // what sounds in them.
    bool clear_sound(TrackId track, DeviceId device) noexcept
    {
        return clears_.try_push(Clear{track, device});
    }

    // Drops the launches and stops that have not happened yet (GRID-41): all of them,
    // those of a track or of a Group's tracks, or those that launching a Scene asked for.
    // What is playing plays on. Each returns false if too many commands are waiting.
    bool cancel_launches() noexcept;
    bool cancel_launch(TrackId track) noexcept;
    bool cancel_scene_launch(SceneId scene) noexcept;
    // Launches the clip from `place` in it rather than from its start marker, on the next
    // boundary of the Project's launch quantization (GRID-51): a tick of a MIDI clip or a
    // stretched audio clip, and seconds into the file of another.
    bool launch_clip_from(TrackId track, ClipId clip, double place) noexcept;
    // Moves the clip that plays on the track, or in a Group those of its tracks, at once
    // (GRID-50): `steps` steps of the Project's launch quantization, or 1/16 notes without any,
    // on, or back with a minus.
    bool nudge(TrackId track, int steps) noexcept;
    // What the next of the Scenes that started since the last call has set, which is what
    // plays: the Project is to have it too (GRID-46).
    [[nodiscard]] std::optional<SceneChange> take_scene_change() noexcept;

    // Records what the tracks do in the Grid (REC-1), from now on or from when the transport
    // plays, until this is called with false or the transport stops; then the last of what
    // take_recorded() gives is that it ends. While it is on, the loop range does nothing
    // (REC-8). UI thread, as are those below.
    void set_recording(bool on) noexcept;
    // Whether it is on, or waits for the transport.
    [[nodiscard]] bool records() const noexcept
    {
        return record_requested_.load(std::memory_order_acquire) != 0;
    }
    // Has what the Audio Track takes in recorded into `sound` too (REC-10, TRK-39), a sound that
    // was just begun with `recorder`: from now on, or from when the recording begins, up to
    // stop_sound() or the recording's end, and for as long after that as what was played by
    // then is on its way in (REC-17). `round_trip` is how long, in frames, a sound takes from
    // the outputs to the track's hardware input (LAT-6). The engine ends the sound.
    struct BegunSound {
        std::uint32_t take = 0; // its number in what take_recorded() gives
        // How many frames after what it was played to is rendered a sound comes in.
        std::uint64_t late = 0;
    };
    // Nothing if the track takes nothing in, or too many are recorded: then the caller ends it.
    [[nodiscard]] std::optional<BegunSound> record_sound(TrackId track,
                                                         std::shared_ptr<SoundRecorder> recorder,
                                                         std::shared_ptr<RecordedSound> sound,
                                                         std::uint64_t round_trip);
    // Has it remembered from now on, whatever is recorded, until stop_sound() or the device
    // goes (REC-38). Nothing if the track takes nothing in, or too many are recorded.
    [[nodiscard]] std::optional<BegunSound> remember_sound(TrackId track,
                                                           std::shared_ptr<SoundMemory> memory,
                                                           std::uint64_t round_trip);
    void stop_sound(std::uint32_t take) noexcept;
    // Records what armed tracks take in into empty Slots, all from the same boundary of the
    // global launch quantization on (GRID-72, GRID-75), and starts the transport if it stands.
    // The sounds are as record_sound() has them. The caller looks at what becomes of each.
    // Nothing, and nothing happens, if a track takes nothing in, too many are recorded, or the
    // transport cannot start.
    struct IntoSlot {
        TrackId track{};
        ClipId clip{};   // Project::reserve_clip_id()
        Tick length = 0; // or 0, until end_slots()
        std::shared_ptr<SoundRecorder> recorder{}; // not of a MIDI Track
        std::shared_ptr<RecordedSound> sound{};
        std::uint64_t round_trip = 0;
    };
    [[nodiscard]] std::vector<std::shared_ptr<SlotRecording>>
    record_into_slots(std::span<const IntoSlot> slots);
    // Those that began together end on their next boundary.
    bool end_slots(std::uint32_t group) noexcept;
    // It ends where it is, or does not begin.
    void stop_slot(SlotRecording& recording) noexcept;
    // What was played up to now, for one of notes.
    void set_slot_notes(SlotRecording& recording, std::vector<MidiNote> notes,
                        std::vector<ControllerCurve> controllers = {});
    // The clip has been in the Project for a while, or there will be none.
    void forget_slot(const std::shared_ptr<SlotRecording>& recording);
    // Whether what is played on armed MIDI Tracks is added to their clips on the Timeline, which
    // then sound on while they are recorded (REC-25). Not before the next recording.
    void set_adds_notes(bool adds) noexcept
    {
        adds_notes_.store(adds, std::memory_order_relaxed);
    }
    [[nodiscard]] bool adds_notes() const noexcept
    {
        return adds_notes_.load(std::memory_order_relaxed);
    }
    // How many bars are counted in when the transport starts from standing while recording waits
    // and a track is armed (REC-19): 0 for none.
    void set_count_in(int bars) noexcept { count_in_.store(bars, std::memory_order_relaxed); }
    // Whether only what lies inside the loop range is recorded, whether that is on or not
    // (REC-21). Recording waits before it and after it, and goes on where the transport comes
    // back into it.
    void set_punches(bool on) noexcept { punches_.store(on, std::memory_order_relaxed); }
    // What came in for so long before the range is recorded too, and lies before the clip.
    static constexpr int seconds_ahead = 10;
    // How many frames after what it was played to was rendered a note comes in from a MIDI
    // input, with a device whose outputs are so late: it comes one buffer after it arrived
    // (SYNC-6).
    [[nodiscard]] std::uint64_t notes_late(std::uint64_t output_latency) const noexcept
    {
        return compensated_latency_ + device_block_frames_ + output_latency;
    }
    // What a track that is played live waits for on its way to the speakers, beside its own
    // Devices and those of its Group (LAT-8). Nothing for any other.
    [[nodiscard]] std::span<const HeldBack> held_back(TrackId track) const;
    // The same for a track whose recordings are placed as heard (REC-13), and what is played on
    // it is: how many frames after what it was heard with was rendered it comes in, for sound
    // and for notes. Nothing for any other track.
    [[nodiscard]] std::optional<std::uint64_t> heard_late(TrackId track) const;
    // Up to which frame of the device take_recorded() has all there is.
    [[nodiscard]] std::uint64_t told_until() const noexcept
    {
        return told_until_.load(std::memory_order_acquire);
    }
    // Whether a track that takes Main is recorded, or about to be (TRK-33). Note previews and
    // what is listened to of a Device's sidechain rest meanwhile.
    [[nodiscard]] bool records_main() const noexcept;
    // Whether a sound is recorded, or about to be, on the track, or its notes are.
    [[nodiscard]] bool records_sound(TrackId track) const noexcept;
    // How many channels what the track takes in needs: 0 if it takes in nothing.
    [[nodiscard]] std::uint32_t taken_channels(TrackId track) const noexcept;
    // The channels of the hardware input it takes, if it takes one and the device has it.
    [[nodiscard]] std::vector<std::uint32_t> taken_hardware(TrackId track) const;
    // Ends the recording if the audio device has gone (REC-33): no block does then. True if
    // it did. Call it regularly while it records.
    bool end_recording_without_device() noexcept;

    [[nodiscard]] std::optional<RecordedEvent> take_recorded() noexcept
    {
        return recorded_->try_pop();
    }
    // The tick up to which it is recorded.
    // Whether it records at this moment, rather than wait for the transport.
    [[nodiscard]] bool recording_now() const noexcept
    {
        return records() && recording_now_.load(std::memory_order_acquire);
    }
    [[nodiscard]] Tick recorded_until() const noexcept
    {
        return recorded_until_.load(std::memory_order_acquire);
    }
    // Whether the recording has ended by itself because take_recorded() did not keep up
    // (REC-9): it is good up to recorded_until(). Until the next begins.
    [[nodiscard]] bool recording_overran() const noexcept
    {
        return recording_overran_.load(std::memory_order_acquire);
    }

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

    // The Retrigger control (LFO-8, TOOL-47), at the first frame of the next block:
    // pressed, with `held`, it starts the Modulator, which a free-running LFO does
    // from its Phase; let go, it lets go of an envelope that nothing else holds.
    // Ignored, on the audio thread, for an LFO that is synced or held, or a
    // Modulator not in the Project as last handed over by update(). UI thread, one
    // thread at a time, like launch_clip(); never allocates. Returns false,
    // sending nothing, if too many are already waiting.
    bool retrigger(ModulatorId modulator, bool held) noexcept;
    // A press and a let-go at once, for an LFO.
    bool retrigger_lfo(ModulatorId lfo) noexcept;

    // Puts a control that a Range mapping or a Lane drives where a hand has it: they wait
    // until it is released (MOD-24, MOD-26), and its value goes there from where it is. It is
    // no part of the Project: undo, saving, stopping the transport and changing between Grid
    // and Timeline do not touch it, and it ends when neither is left (MOD-27).
    void take_over(const ModulationDestination& destination, double value);
    // Gives it back to them, in release_seconds (MOD-25), or all of them, and the tempo and
    // time signature that the transport holds (TMP-11).
    void release(const ModulationDestination& destination);
    void release_all();
    // Those held, in the order they were taken.
    [[nodiscard]] std::span<const HeldControl> held_controls() const noexcept { return held_; }
    [[nodiscard]] const HeldControl* held(const ModulationDestination& destination) const noexcept;
    static constexpr double release_seconds = 0.05;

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
    // A Layer's level after its strip (STK-10), as track_level() is a track's.
    [[nodiscard]] LevelReading layer_level(LayerId layer) noexcept;
    // What a Device puts out (UI-82), in the same way: silence while it is switched off or
    // cannot play.
    [[nodiscard]] LevelReading device_level(DeviceId device) noexcept;
    [[nodiscard]] LevelReading main_level() noexcept { return main_level_.read(); }

    // What a Destination's Offsets move it to (MOD-6) at the last frame rendered,
    // in its own units, as the document has them: a volume or a level in dB, a
    // mute 0 or 1, a CV level in volts, a plugin parameter in the plugin's own
    // range. Published by the audio thread once a block, like the meters. None for
    // a Destination that is not modulated, or not yet rendered, or, for a CV
    // level, that sends to no CV output there is. Call from the UI thread.
    [[nodiscard]] std::optional<double>
    modulated(const ModulationDestination& destination) noexcept;
    // The Base Value of one that a Range mapping or a Lane drives, before the Offsets: where
    // that, or the hand that holds it, puts it. None while its control sets it, or if it has
    // not been played yet. UI thread.
    [[nodiscard]] std::optional<double>
    driven_base(const ModulationDestination& destination) noexcept;
    // How late the Amount's modulation gets to what it moves (FOL-7, FOL-8, UI-37),
    // in the graph that plays. None if it is not there. UI thread.
    [[nodiscard]] std::optional<ModulationLateness> amount_lateness(AmountId amount) noexcept;
    // The Modulator's output at the last frame rendered, from -1 to +1, after its
    // Level and Bias (UI-34). None if it is not rendered yet. UI thread.
    [[nodiscard]] std::optional<double> modulator_output(ModulatorId modulator) noexcept;
    // The volts at any output of a module at the last frame rendered. UI thread.
    [[nodiscard]] std::optional<double> output_volts(const ModuleOutput& output) noexcept;
    // The step that a row of a Gate Sequencer is at, from 0. None while it does not run.
    // UI thread.
    [[nodiscard]] std::optional<std::size_t> gate_step(ModulatorId module,
                                                       std::size_t row) noexcept;
    // From now on these signals are there for read_scope(), until others are asked for or none
    // (TOOL-62). It is no edit, and changes nothing that sounds (TOOL-65). Returns the number
    // that their parts will have: those of the signals before may still come. UI thread.
    std::uint32_t watch(const ScopeSignals& signals);
    // The next part of them, or false if that is all until now. UI thread.
    [[nodiscard]] bool read_scope(ScopePart& into);
    // The same for each voice that is in use, of one that is per voice (VOX-1).
    [[nodiscard]] std::vector<double> voice_outputs(ModulatorId modulator);
    // What an effect that comes with Evenflow published for its panel since the
    // last call (CMP-7): the input peak and the largest reduction since the
    // previous read, in dB. None if no graph plays or it has no reading.
    [[nodiscard]] std::optional<EffectReading> effect_readings(DeviceId device) noexcept;
    // How loud a Hardware Device sent and was answered since the last call. UI thread.
    [[nodiscard]] GearLevels gear_levels(DeviceId device) noexcept;
    // The latest `into.size()` frames (at most a few thousand) of what goes into or
    // comes out of a parametric EQ, for its panel's spectrum (PEQ-7): the middle of
    // the two sides, oldest first. None if no graph plays or the device keeps none.
    // UI thread.
    [[nodiscard]] std::optional<EffectSound> effect_sound(DeviceId device, EffectSignal where,
                                                          std::span<float> into) noexcept;
    // Problems that need the user (UI-22), oldest first. Only the audio thread
    // posts them; call this from one consumer thread only, normally the UI.
    [[nodiscard]] std::optional<Problem> pop_problem() noexcept { return problems_.try_pop(); }

    // How many problems were lost because the UI had not drained the queue.
    [[nodiscard]] std::uint64_t dropped_problems() const noexcept
    {
        return dropped_problems_.load(std::memory_order_relaxed);
    }

    // Asks the audio thread to post one ProblemKind::test problem, to check the
    // path from the engine to the status bar. Any thread, real-time safe.
    void request_test_problem() noexcept
    {
        test_problem_requested_.store(true, std::memory_order_release);
    }

private:
    // UI thread. Compiles `project` for the device rate and hands it over.
    // Notes, or offline waits for, the transients that cut clips and are still looked for.
    void await_transients(const Project& project);
    void compile(const Project& project);
    void hold_starts(RenderGraph& graph);
    struct Converted;
    // UI thread. The audio a clip holding `audio` plays at the device rate.
    std::shared_ptr<const AudioData> at_device_rate(const std::shared_ptr<const AudioData>& audio);
    // The same, backwards (TED-10): shared too by the clips that play it.
    std::shared_ptr<const AudioData> backwards(const std::shared_ptr<const AudioData>& audio);
    // Its copy that is there already, or none.
    Converted* converted(const std::shared_ptr<const AudioData>& audio, bool reversed);
    // Converts the audio of every clip that at_device_rate() will be asked for and
    // has no copy of, several at a time: a Project may open with hundreds.
    void convert_clips(const Project& project);
    // The stretchers for `track`'s clips in Smooth (AUD-30).
    std::shared_ptr<StretcherPool> stretchers_for(TrackId track, const PitchSetting& pitch);

    // Audio thread only.
    void process_device_block(const AudioBlock& block) noexcept EVENFLOW_REALTIME;
    void process_block(const AudioBlock& block) noexcept EVENFLOW_REALTIME;
    // Whether the transport can go where it is to go.
    [[nodiscard]] bool jump_is_ready() noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool any_armed() const noexcept EVENFLOW_REALTIME;
    // Whether what is played on the track now is heard: its hardware input, or notes from a port.
    [[nodiscard]] bool plays_live(const Track& track) const;
    // Those tracks, and those of `live_` on which a clip still plays.
    [[nodiscard]] std::vector<TrackId> live_now() const;
    [[nodiscard]] std::vector<Outboard> outboards_now() const;
    // The Outboard that the hardware input belongs to and that is ahead, if there is one.
    [[nodiscard]] const Outboard* outboard_of(const InputChannels& input) const;
    // Compiles again if those have changed and it makes a difference. Returns whether it did.
    bool follow_live();
    // The range that alone is recorded, if there is one.
    [[nodiscard]] const LoopRange* punch_range() const noexcept EVENFLOW_REALTIME;
    // Where in the block another part of it begins: the song's (Transport::next_change()), or an
    // end of the range that is recorded.
    [[nodiscard]] std::optional<Tick> next_change(const TransportBlock& block) const noexcept
        EVENFLOW_REALTIME;
    // A stop or a return to the Timeline while the transport is stopped.
    void apply_standing(const ClipCommand& command) noexcept EVENFLOW_REALTIME;
    void prepare_place(const TransportBlock& transport) noexcept EVENFLOW_REALTIME;
    // What the transport did over `block`, all of it or a part that a Scene's tempo or time
    // signature begins or ends.
    void render_block(const AudioBlock& block, const TransportBlock& transport) noexcept
        EVENFLOW_REALTIME;
    // The part of `block` from frame `from` on, whose transport is `transport`.
    void render_part(const AudioBlock& block, std::uint32_t from,
                     const TransportBlock& transport) noexcept EVENFLOW_REALTIME;
    // The transport takes up the Scene's tempo and time signature (GRID-45).
    void change_to_scene(const SceneNode& scene) noexcept EVENFLOW_REALTIME;
    // Once for each block: the clock source `graph` has, after it took in the block,
    // or null (SYNC-10).
    [[nodiscard]] const IncomingClock* follow_clock(const AudioBlock& block,
                                                    const RenderGraph* graph) noexcept
        EVENFLOW_REALTIME;
    void post_problem(const Problem& problem) noexcept EVENFLOW_REALTIME;
    // Where the song is, while a track is armed (RecordedEvent::kept).
    void tell_song(const TransportBlock& block) noexcept EVENFLOW_REALTIME;
    // What the tracks do in the block begun.
    void record(const TransportBlock& block) noexcept EVENFLOW_REALTIME;
    // What the MIDI Tracks take that are armed or heard, once their notes are played.
    void tell_places(RenderGraph& graph, const TransportBlock& transport) noexcept
        EVENFLOW_REALTIME;
    void tell_notes(RenderGraph& graph) noexcept EVENFLOW_REALTIME;
    void record_sounds(const TransportBlock& block, bool anew) noexcept EVENFLOW_REALTIME;
    // None if the track takes nothing in.
    [[nodiscard]] std::unique_ptr<SoundTake> make_take(TrackId track,
                                                       std::shared_ptr<SoundRecorder> recorder,
                                                       std::shared_ptr<RecordedSound> sound,
                                                       std::uint64_t round_trip);
    // Before it is recorded: whether what comes in goes into the files already.
    void come_nearer(bool nears) noexcept EVENFLOW_REALTIME;
    // Whether the song goes on at another speed from here on, as far as that is to be told.
    // The last speed, as ticks a frame, and whether it was the same in the part before.
    struct ToldSpeed {
        double speed = 0.0;
        bool steady = false;
    };
    [[nodiscard]] static bool goes_otherwise(ToldSpeed& told, const TransportBlock& block,
                                             bool anew) noexcept EVENFLOW_REALTIME;
    // On which frames it is on its beats, and `here`.
    void tell_places(const TransportBlock& block, bool here) noexcept EVENFLOW_REALTIME;
    // They take in what was played up to that frame, and are over.
    void leave_sounds(std::uint64_t frame) noexcept EVENFLOW_REALTIME;
    // The device's frame on which a tick of the block, or its end, is rendered.
    [[nodiscard]] std::uint64_t frame_of(const TransportBlock& block, Tick tick) const noexcept
        EVENFLOW_REALTIME;
    // Of the newest graph. UI thread.
    [[nodiscard]] TakenIn taken_in(TrackId track) const noexcept;
    // Ends the recording and every sound, for want of a device.
    void close_recording() noexcept EVENFLOW_REALTIME;
    void apply_commands(const TransportBlock& transport) noexcept EVENFLOW_REALTIME;
    void apply_previews() noexcept EVENFLOW_REALTIME;
    void apply_bends() noexcept EVENFLOW_REALTIME;
    void apply_retriggers() noexcept EVENFLOW_REALTIME;
    // Tells the recording, if there is one; without room it ends.
    void tell(const RecordedEvent& event) noexcept EVENFLOW_REALTIME
    {
        recorded_all_ = recorded_all_ && recorded_->try_push(event);
    }
    void apply_hands(const TransportBlock& block) noexcept EVENFLOW_REALTIME;
    // Sends what waits in unsent_hands_, as far as there is room.
    void send_hands();
    void send_hand(const HeldControl& control, bool holds);
    // Lets go of the controls whose Range mapping is not in the Project any more.
    void let_go_of_gone(const Project& project);
    void apply(const ClipCommand& command, const TransportBlock& transport) noexcept
        EVENFLOW_REALTIME;

    static constexpr std::size_t problem_capacity = 256;
    static constexpr std::size_t command_capacity = 256;
    static constexpr std::size_t preview_capacity = 64;
    static constexpr std::size_t bend_capacity = 256;
    static constexpr std::size_t retrigger_capacity = 64;
    static constexpr std::size_t hand_capacity = 256;

    Transport transport_;
    Metronome metronome_;
    PerformanceMonitor performance_;
    SpscQueue<Problem, problem_capacity> problems_;
    std::atomic<std::uint64_t> dropped_problems_{0};
    std::atomic<bool> test_problem_requested_{false};
    std::atomic<bool> silence_requested_{false};
    // The place that is being got ready, if any, and for how many frames more the transport
    // waits for that if it is to go there.
    struct Preparing {
        std::optional<Tick> at{};
        Tempo tempo{};
        std::int64_t left = 0;
        std::int64_t disk_left = 0; // the same for what comes from the disk (DSK-3)
    };
    Preparing preparing_;
    bool waits_for_disk_ = false; // AudioFormat::waits_for_disk
    // What cuts clips in the graph and is still looked for (AUD-51).
    std::vector<std::shared_ptr<const FoundTransients>> awaited_;
    // The selected track's id, or 0, which no track has.
    std::atomic<std::uint64_t> selected_track_{0};
    std::atomic<MainOutputs> main_outputs_{};
    static_assert(std::atomic<MainOutputs>::is_always_lock_free);
    // Set by release(): until the next prepare(), every output reads 0 (CV-7).
    std::atomic<bool> released_{false};
    std::atomic<AudioCallback*> guest_{nullptr}; // who plays on the device instead
    std::atomic<std::uint64_t> device_runs_{0};
    AudioFormat format_{.sample_rate = 0.0};     // UI thread: of the last prepare()
    bool compiles_anew_ = false;                 // UI thread: update_anew()
    // Audio thread (and prepare()): the notes were ended after release().
    bool midi_silenced_ = false;

    // UI thread to audio thread.
    SpscQueue<ClipCommand, command_capacity> commands_;
    // And back.
    SpscQueue<SceneChange, 16> scene_changes_;
    static constexpr std::size_t recorded_capacity = 4096;
    using RecordedQueue = SpscQueue<RecordedEvent, recorded_capacity>;
    // Apart, since an Engine with it inside is too large for the stack on Windows.
    std::unique_ptr<RecordedQueue> recorded_ = std::make_unique<RecordedQueue>();
    std::vector<TrackOutput> track_outputs_;
    std::map<TrackId, std::size_t> output_latencies_; // of those
    std::map<TrackId, std::vector<HeldBack>> held_back_; // of those that are played live
    std::map<TrackId, std::size_t> starts_late_; // how late the clips of each go into its chain
    std::optional<Tick> stop_at_;
    std::atomic<int> count_in_{0};
    std::atomic<bool> punches_{false};
    // Which recording is wanted, or 0 for none.
    std::atomic<std::uint32_t> record_requested_{0};
    std::uint32_t recordings_ = 0; // UI thread: how many there were
    std::atomic<bool> recording_overran_{false};
    std::atomic<Tick> recorded_until_{0};
    std::atomic<bool> recording_now_{false};
    // Audio thread only: the tick after the last one recorded, while it records.
    std::optional<Tick> records_from_{};
    std::uint32_t records_for_ = 0; // which recording that is
    bool recorded_all_ = true;      // the queue had room so far
    bool outside_ = false;          // the range, after it was recorded there
    bool records_round_ = false; // the loop range counts for this recording (REC-22)
    std::optional<Tick> went_round_; // from there, just before this part of the block
    // The tick after the last one played on the way to the range, and from which frame on what
    // comes in counts already, also in a count-in.
    std::optional<Tick> nears_from_{};
    std::optional<std::uint64_t> ahead_from_{};
    std::uint64_t records_from_frame_ = 0; // on which that tick is
    // The device's frames since the engine was made, before this block, and before the part of
    // it that is rendered.
    std::uint64_t device_frame_ = 0;
    std::uint32_t part_from_ = 0;
    bool device_lost_some_ = false; // before this block (REC-32)
    std::uint32_t device_lost_ = 0; // about how many frames, as the clock has it
    std::int64_t block_began_ = 0;
    std::uint32_t frames_before_ = 0; // of the block before
    std::uint64_t seen_xruns_ = 0;
    // What the places of the song lie by (RecordedEvent::Kind::passes), of what is recorded and
    // of the song that is told while a track is armed: up to where that was, and on which frame.
    ToldSpeed recorded_speed_{};
    ToldSpeed song_speed_{};
    std::optional<Tick> song_from_{};
    std::uint64_t song_from_frame_ = 0;
    // The sounds that are recorded.
    std::unique_ptr<SoundTakes> sounds_;
    std::uint32_t sounds_begun_ = 0; // UI thread
    // UI thread: into Slots, until they are forgotten.
    std::vector<std::shared_ptr<SlotRecording>> slots_;
    std::uint32_t slot_groups_ = 0;
    std::atomic<bool> adds_notes_{false};
    std::atomic<std::uint64_t> told_until_{0};
    // Whether a block runs, and whether the recording was closed since release().
    std::atomic<bool> in_block_{false};
    std::atomic<bool> closed_{false};
    // What it was last told.
    std::optional<Tempo> recorded_tempo_{};
    std::optional<TimeSignature> recorded_signature_{};
    // UI thread: the last tempo and time signature the Transport was given, or gave.
    Tempo known_tempo_;
    TimeSignature known_signature_;
    SpscQueue<PreviewCommand, preview_capacity> previews_;
    SpscQueue<BendCommand, bend_capacity> bends_;
    SpscQueue<HandPress, retrigger_capacity> retriggers_;
    SpscQueue<HandMove, hand_capacity> hands_;
    // UI thread only: the controls held, and the moves the queue had no room for, one for
    // each control at most.
    std::vector<HeldControl> held_;
    std::vector<HandMove> unsent_hands_;

    // UI thread only: what update() last compiled, to compile it again if the
    // device's rate changes, and the converted audio made for it.
    struct Converted {
        std::shared_ptr<const AudioData> source; // keeps the key's address unique
        std::shared_ptr<const AudioData> audio;
        bool reversed = false;
        bool used = false;
    };
    std::optional<Project> compiled_project_;
    // What the clips that are played from the disk begin with stays in memory (DSK-2).
    std::vector<std::shared_ptr<const HeldStart>> held_starts_;
    std::vector<CvOutput> cv_outputs_;
    std::vector<HardwareOutput> hardware_outputs_;
    std::vector<HardwareInput> hardware_inputs_;
    std::vector<CvInput> cv_inputs_;
    std::vector<Outboard> outboards_;
    // Those of the graph compiled last, and its output of the metronome.
    std::vector<Outboard> outboards_early_;
    std::int32_t click_output_ = -1;
    std::size_t main_takes_ = 0; // RenderGraph::main_takes()
    std::optional<CvClockSource> cv_clock_;
    // With the inputs it names, if it can be followed; and how many there have been.
    std::optional<CvClockInputs> cv_clock_inputs_;
    std::uint64_t cv_clocks_ = 0;
    ScopeSignals watched_{};
    std::uint32_t watched_number_ = 0;
    std::shared_ptr<ScopeFeed> scope_{}; // from the first signal on
    std::vector<TrackId> armed_; // in the order they were
    // Those that are played live, or were and have not come to rest since: nothing holds them
    // back in the graph (LAT-8).
    std::vector<TrackId> live_;
    InputMeters input_meters_;
    RoundTripTest round_trip_test_;
    AnswerTest answer_test_;
    bool begin_test(const std::string& input, TrackId track, std::optional<HardwareOutput> clicks);
    // Audio thread: a short one, on the output that is tested.
    void click(const AudioBlock& block) noexcept EVENFLOW_REALTIME;
    TrackId answers_{};       // written while that does not run
    std::optional<HardwareOutput> clicks_; // instead of a note: the same
    bool answer_due_ = false; // in this block: the audio thread's
    OscillatorLink oscillator_link_;
    std::vector<const float*> heard_inputs_; // while that runs
    bool played_ = false;                    // the transport, in the block before
    bool silenced_ = false;                  // Stop all sound came in this block
    std::vector<MidiOutputPort> midi_outputs_;
    std::vector<MidiInputPort> midi_inputs_;
    std::uint32_t device_rate_ = 0; // 0 until prepare()
    std::vector<Converted> converted_;
    // Each track's stretchers for each pitch setting its clips in Smooth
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

    std::size_t compensated_latency_ = 0; // UI thread

    // What update() compiled, on its way to the audio thread, playing, and on its
    // way back.
    GraphsInPlay<RenderGraph> graphs_;
    // Renders them into left_ and right_, a block at a time.
    std::unique_ptr<BlockRenderer> block_renderer_;
    DeviceId listened_{}; // what it was told to listen to

    // Audio thread only (and prepare(), while no block is processed).
    // The tracks whose sound is to be cleared.
    struct Clear {
        TrackId track;
        std::optional<DeviceId> device; // all of its chain, without one
    };
    SpscQueue<Clear, command_capacity> clears_;
    // Launches that arrived in a block where the transport was stopped, kept
    // for one block: the transport's play sent with them may come one block
    // later (see launch_clip()).
    std::array<ClipCommand, command_capacity> deferred_{};
    std::size_t deferred_count_ = 0;
    // The Scene that plays and the one to come, by hand or by itself.
    std::unique_ptr<ScenePlayer> scenes_;
    // A part of a block that is split, for as many outputs and ports as there are.
    std::vector<float*> rest_outputs_;
    std::vector<MidiBuffer> rest_midi_in_;
    std::vector<const MidiBuffer*> rest_midi_inputs_;
    std::vector<MidiBuffer> rest_midi_out_;
    std::vector<MidiBuffer*> rest_midi_outputs_;
    std::vector<const float*> rest_inputs_;
    std::size_t fade_frames_ = 1;
    // Audio thread only: stopping all sound (TR-14). The outputs fade out; all is emptied;
    // and after some blocks, in which plugins empty themselves, the outputs open again.
    void begin_silence() noexcept EVENFLOW_REALTIME;
    void end_notes(std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME;
    void silence_outputs(const AudioBlock& block, std::size_t first,
                         std::size_t frames) noexcept EVENFLOW_REALTIME;
    void go_on_clearing() noexcept EVENFLOW_REALTIME;
    Clearing silence_;
    std::atomic<bool> rests_{false};
    GainRamp rest_; // 1 while it does not
    bool notes_end_ = false; // in the block to come
    // Audio thread (and prepare()): how long a previewed note lasts, in frames.
    std::uint32_t preview_frames_ = 1;
    double seconds_per_frame_ = 0.0;
    // Audio thread only once prepared: what came in on the MIDI input ports.
    std::unique_ptr<LiveMidi> live_midi_;
    // Audio thread only once prepared: what each MIDI output port is still to
    // send, held back until the audio of the same time leaves (LAT-1).
    std::vector<MidiDelay> midi_delays_;
    std::vector<MidiClock> midi_clocks_;
    // Audio thread only once prepared: the clock source (SYNC-10, SYNC-17), and what
    // hears it.
    ClockSource clock_source_;
    IncomingClock incoming_clock_;
    CvClockGates cv_clock_gates_;
    // Its messages in the block, as late as the port's offset makes them (SYNC-3).
    MidiBuffer clock_messages_;
    MidiDelay clock_delay_;
    std::vector<double> left_; // Main's sum
    std::vector<double> right_;
    // The device's longest block, which is rendered in parts if it is longer than those.
    std::size_t device_block_frames_ = 1;
    std::size_t ramp_frames_ = 1;
    std::vector<double> click_; // the metronome, mono
    std::size_t meter_slot_frames_ = 1;
    LevelMeter main_meter_; // Main after its volume (MIX-5, MIX-7)
    PublishedLevel main_level_;
};

} // namespace evenflow::engine
