// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A Sandbox (ADR 0005, ADR 0014): a separate process, `evenflow-sandbox`, that
// runs plugins, so a crashing plugin cannot take the app down. It hosts CLAP
// plugins directly with the CLAP headers, and VST3 plugins with the VST3 SDK's
// interfaces and module loading (PLG-24).
//
// Other threads load plugins into it, each into a slot, and unload them; each
// waits for the answer. Requests are served one at a time, in step with the
// Sandbox's own main thread, so a loader thread can hold a slow load (PLG-13)
// while the UI thread goes on: unload() never waits behind one (it is deferred),
// but a call that needs an answer, such as parameters(), waits its turn. The audio thread hands it one block at a time (PLG-11):
// it names the slots to run and their order, writes their input and events into
// memory both processes share, wakes the Sandbox, and waits a bounded time for
// the output, within the same block. A slot can take the output of the slot
// before it, so a track's chain of effects costs one round trip, and every chain
// in the Sandbox shares it. With several Sandboxes (PLG-10) the engine begins
// and submits each that has work, then waits for each in turn. Nothing on the audio-thread side allocates, locks or
// performs I/O; its one wait is bounded (ADR 0014).
//
// A Sandbox that does not answer in time (it is slow, stopped, or has crashed)
// never holds up the audio thread past the wait it was given: wait() says it is
// late, and until it has caught up with that block begin_block() refuses new
// ones at once, without waiting. Detecting a crash and reloading is for the
// owner, from the UI thread (running(); #55).

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine {

// One event for a plugin, at a frame in the block (PLG-23, PLG-24). Format
// neutral: the Sandbox turns it into the plugin format's own event. Plain
// bytes, so it crosses to the Sandbox without allocating.
// The expressions of a note that an event can tell, by the numbers that CLAP has for them, and
// with its values: volume up to 4, pan from 0 to 1, tuning in semitones, the others up to 1.
inline constexpr std::uint32_t expression_volume = 0;
inline constexpr std::uint32_t expression_pan = 1;
inline constexpr std::uint32_t expression_tuning = 2;
inline constexpr std::uint32_t expression_slide = 5; // its brightness
inline constexpr std::uint32_t expression_pressure = 6;

// How a plugin is told what single notes have beside their pitch and velocity (MPE-5).
enum class ExpressionWay : std::uint8_t {
    most_recent, // it cannot be: that of the most recent note, as controllers on its channel
    each_note,   // by events for that note
    channels,    // as MPE: each note on a channel of its own, with its controllers
};

struct PluginEvent {
    enum class Kind : std::uint8_t {
        note_on,
        note_off,
        note_choke,
        note_expression,
        param_value,
        param_mod,
        midi,
    };
    Kind kind = Kind::param_value;
    std::uint32_t offset = 0; // the frame in the block it happens on
    // Which notes it concerns; -1 for any (the format's wildcard).
    std::int32_t note_id = -1;
    std::int16_t port = -1;
    std::int16_t channel = -1;
    std::int16_t key = -1;
    // The parameter (param_value, param_mod) or the expression (note_expression).
    std::uint32_t id = 0;
    // The velocity (notes), the parameter's plain value, the modulation amount,
    // or the expression's value.
    double value = 0.0;
    // Of a note_on: how far above its key the note is, in semitones (TOOL-53).
    double tune = 0.0;
    // A MIDI message's three bytes (midi).
    std::array<std::uint8_t, 3> midi{};
};

// What a plugin is told of the transport from a frame of its block on (PLG-73): where the sound
// it gets there belongs. Positions are in quarter notes from the start. Format neutral, and
// plain bytes, as an event.
struct PluginTransport {
    std::uint32_t frame = 0;
    bool playing = false;
    bool loops = false; // it will go round in the loop range
    std::uint16_t numerator = 4;
    std::uint16_t denominator = 4;
    std::int32_t bar = 0; // from 0
    double bpm = 120.0;
    double quarters = 0.0;
    double seconds = 0.0; // at this tempo
    double bar_start = 0.0;
    double loop_start = 0.0;
    double loop_end = 0.0;
};

// A note that a plugin says has ended, its release too (VOX-7), as the note that started it
// had them; -1 where the plugin did not say.
struct EndedNote {
    std::int32_t note_id = -1;
    std::int16_t channel = -1;
    std::int16_t key = -1;
};

// One parameter a plugin publishes (PLG-20): what a generic panel lists and
// what a value change names. Format neutral; the values are the plugin's plain
// ones, in its own range.
struct PluginParameter {
    // The format's id for it: what a param_value event names.
    std::uint32_t id = 0;
    std::string name;
    // The group it belongs to, as the plugin names it; may be empty.
    std::string module;
    double min = 0.0;
    double max = 1.0;
    double default_value = 0.0;
    // Its value when it was asked for.
    double value = 0.0;
    // Only whole numbers from min to max make sense.
    bool stepped = false;
    // The plugin marks it hidden or read-only: a generic panel does not list it.
    bool hidden = false;
    bool read_only = false;
    // The plugin takes modulation of it (param_mod), which leaves its value alone
    // (PLG-23).
    bool modulatable = false;
    // And of each note for itself, by its note id (VOX-3).
    bool per_note = false;
    // It is ours, not the plugin's, whose state does not have it (MPE-6).
    bool ours = false;
};

// What the plugin itself did to one of its parameters, most often because its
// user moved a control in its own editor (PLG-22). Not what the engine sent it.
struct PluginEdit {
    enum class Kind : std::uint8_t {
        // The user takes hold of the control, and lets go of it. Not every plugin
        // says so, and one value may come without either.
        begin,
        end,
        // The parameter has this value now.
        value,
        // The same, but the plugin only said that values changed, as when its user
        // picks a preset. Where modulation moves the parameter by its value, it may
        // be that.
        reported,
    };
    Kind kind = Kind::value;
    std::uint32_t parameter = 0;
    // As a param_value event's; 0 for a begin or an end.
    double value = 0.0;

    friend bool operator==(const PluginEdit&, const PluginEdit&) = default;
};

// The Sandbox could not be started, did not answer in time, or refused a
// request; the message says which and why.
class SandboxError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct SandboxOptions {
    // The Sandbox executable, `evenflow-sandbox`, built next to the app.
    std::filesystem::path executable;
    // How long the UI thread waits for the Sandbox to start, or to answer a
    // request such as loading a plugin, before it gives up.
    std::chrono::milliseconds reply_timeout{10'000};
    // Its plugins are told that they do not run in real time, as in an export (EXP-14).
    bool offline = false;
};

// Where one plugin instance lives in its Sandbox.
enum class SandboxSlot : std::uint32_t {};

// A plugin's own editor (PLG-30): not open, in a window the user sees, or in one
// that is hidden until all are shown again.
enum class PluginEditorState : std::uint8_t { closed, shown, hidden };

// An edit made by the plugin in one slot.
struct SandboxEdit {
    SandboxSlot slot{};
    PluginEdit edit{};

    friend bool operator==(const SandboxEdit&, const SandboxEdit&) = default;
};

class Sandbox {
public:
    // The longest block it takes: the largest buffer size there is (IO-3).
    static constexpr std::uint32_t max_block_frames = 4096;
    // How many plugin instances one Sandbox holds.
    static constexpr std::uint32_t slot_capacity = 64;
    // How often it can be told of the transport in a block.
    static constexpr std::uint32_t transport_capacity = 8;
    // The longest latency it lets a plugin report, in frames.
    static constexpr std::uint32_t max_latency = 1u << 18;
    // How many outputs a plugin may have after its first; any more are left out.
    static constexpr std::uint32_t further_outputs = 32;
    // How many of those can be wanted in one block, of all its plugins together.
    static constexpr std::uint32_t further_in_block = 128;
    // How many events one plugin instance takes in one block.
    static constexpr std::uint32_t event_capacity = 2048;
    // How many bytes of a plugin's state cross to or from the Sandbox in one
    // request; a larger state goes in pieces of this size.
    static constexpr std::uint32_t state_chunk = 64 * 1024;
    // The largest state it takes.
    static constexpr std::uint64_t max_state_bytes = 256ull * 1024 * 1024;
    // How much later than on time it may be, in seconds of blocks: see
    // count_block().
    static constexpr double max_late_seconds = 5.0;

    // Starts the Sandbox process and waits until it answers. Throws
    // SandboxError (or ipc::IpcError) if it cannot.
    explicit Sandbox(const SandboxOptions& options);
    // Asks the process to unload its plugins and end, and ends it if it does
    // not do so promptly. No audio-thread call may be running.
    ~Sandbox();
    Sandbox(const Sandbox&) = delete;
    Sandbox& operator=(const Sandbox&) = delete;
    Sandbox(Sandbox&&) = delete;
    Sandbox& operator=(Sandbox&&) = delete;

    // ---- Control: any thread but the audio thread --------------------------------
    //
    // These may be called from several threads at once, for instance a loader
    // thread and the UI thread; each request is served alone, in turn.

    // Loads plugin `plugin_id` of `format` from `file` (a `.clap` file or, on
    // macOS, bundle; a `.vst3` bundle, or file on Windows) into a free slot,
    // and activates it for blocks of up to `max_frames` frames at
    // `sample_rate`. It has one stereo input and one stereo output (TRK-4).
    // A VST3 plugin's id is its class id in 32 hexadecimal digits, and its
    // parameter values are normalised (0 to 1), or for a stepped parameter
    // its step (0 to the number of steps). `sidechain` is as for activate(). Throws
    // SandboxError, saying why, if the Sandbox has no free slot, cannot load it, or does
    // not answer.
    [[nodiscard]] SandboxSlot load(PluginFormat format, const std::filesystem::path& file,
                                   const std::string& plugin_id, double sample_rate,
                                   std::uint32_t max_frames, bool sidechain = false);
    // Activates the plugin in `slot` again, for another rate or block size
    // (IO-5), or with or without a `sidechain` (SIDE-1), which some plugins act on only if
    // told that there is one. Throws SandboxError. Blocks handed over meanwhile may play it
    // as silence.
    void activate(SandboxSlot slot, double sample_rate, std::uint32_t max_frames,
                  bool sidechain = false);
    // A device waits for each block, which lasts so long: its plugins are to come before what
    // other programs do (RT-3).
    void play_in_time(std::chrono::nanoseconds block) noexcept;
    // Whether the plugin in `slot` has an input for a sidechain. No round trip.
    [[nodiscard]] bool takes_sidechain(SandboxSlot slot) const noexcept;
    // Whether single notes of it can have a pitch between two keys (SCL-5).
    [[nodiscard]] bool tunes_notes(SandboxSlot slot) const noexcept;
    [[nodiscard]] ExpressionWay expression_way(SandboxSlot slot) const noexcept;
    // Deactivates and destroys the plugin in `slot`, which no block handed over
    // from now on may name. Does nothing for a slot not in use; never throws.
    // If another thread has a request in flight (a slow load), it does not wait
    // for it: the unload is done as soon as that request is. Until then the
    // slot stays taken.
    void unload(SandboxSlot slot) noexcept;
    // The parameters the plugin in `slot` publishes, in its order, hidden and
    // read-only ones included, with their current values (PLG-20). A round trip
    // to the Sandbox's main thread, so not for the audio thread; a value set
    // from a block is seen once the plugin has processed that block. Throws
    // SandboxError if the slot holds no plugin or the Sandbox does not answer.
    [[nodiscard]] std::vector<PluginParameter> parameters(SandboxSlot slot);
    // The names of the outputs the plugin in `slot` has after its first, in its order
    // (PLG-60), at most further_outputs. One the plugin does not name gets one. Otherwise
    // as parameters().
    [[nodiscard]] std::vector<std::string> outputs(SandboxSlot slot);
    // The plugin's own state in `slot` (PRJ-13): the opaque bytes the plugin
    // writes for itself, which only it can read. Empty if the plugin has no
    // state to save. A state larger than state_chunk crosses in pieces, all in
    // one go, so no other request comes between them. A round trip (or
    // several) to the Sandbox's main thread, so not for the audio thread.
    // Throws SandboxError if the slot holds no plugin, the plugin cannot save,
    // the state is larger than max_state_bytes, or the Sandbox does not answer.
    [[nodiscard]] std::optional<std::string> save_state(SandboxSlot slot);
    // Gives the plugin in `slot` a state it saved, as above. Throws
    // SandboxError if the slot holds no plugin, the plugin refuses the bytes
    // (what it then holds is up to it: load a plugin afresh to be sure of its
    // defaults), or the Sandbox does not answer.
    void load_state(SandboxSlot slot, std::string_view state);
    // How late the output of the plugin in `slot` is, in frames, as it reports
    // it (LAT-1), at most max_latency. As of the last load(), activate() or
    // load_state() for the slot; a plugin may change it at any time after
    // (LAT-2), and is then silent for a moment while the Sandbox activates it
    // again. No round trip, so it may be read often. 0 for a slot not in use.
    [[nodiscard]] std::uint32_t latency(SandboxSlot slot) const noexcept;
    // What the plugins did to their own parameters since the last call, in the
    // order they did it (PLG-22). No round trip, so it may be called often; one
    // thread at a time. If nobody calls it for long, only the last value of each
    // parameter is certain to be kept.
    [[nodiscard]] std::vector<SandboxEdit> take_edits();
    // Opens the editor of the plugin in `slot` in a window of its own, titled
    // `title` (PLG-30), or brings the one it has to the front. Under X11 the window
    // stays in front of `owner`, the id of one of the application's windows, if
    // given. The plugin may take a while to make its editor. Throws SandboxError,
    // saying why: the plugin has no editor, there is no desktop to show it on...
    void open_editor(SandboxSlot slot, const std::string& title, std::uint64_t owner = 0);
    // Closes it; does nothing without one. This and the next two throw SandboxError
    // as the others do.
    void close_editor(SandboxSlot slot);
    void title_editor(SandboxSlot slot, const std::string& title);
    // Shows every editor that is open, or hides it for later (PLG-30).
    void show_editors(bool show);
    // Whether the plugin in `slot` has its editor open, which the user may close at
    // any time. No round trip, so it may be asked often. Once the Sandbox has ended
    // it stays what it was.
    [[nodiscard]] PluginEditorState editor_state(SandboxSlot slot) const noexcept;
    // Whether the process still runs.
    [[nodiscard]] bool running() noexcept;
    // Whether it can be counted on no more: the process has ended, or it missed
    // its deadline again and again (count_block(), PLG-12). Never false again.
    [[nodiscard]] bool failed() noexcept;
    // Whether the plugin in `slot` is in the middle of a block: where that does not end, or
    // the process has ended, it is at fault. Plugins run side by side, but of a crash only the
    // one that did it is told. No round trip.
    [[nodiscard]] bool runs_now(SandboxSlot slot) const noexcept;
    // Ends the process at once, without asking it: for one that has failed. A
    // request in flight then throws SandboxError, and later ones do too.
    void end() noexcept;
    [[nodiscard]] std::int64_t process_id() const noexcept { return process_.id(); }

    // ---- Audio thread (one thread at a time) ------------------------------------
    //
    // A block: begin_block(), then for each slot, in the order they run,
    // add_to_block() and its input and events; then submit(), and wait() for
    // the output.

    // Starts a block of `frames` frames (at most max_block_frames). False if
    // the Sandbox has not finished the block before (it was late): nothing
    // may be added or submitted then, and the block's plugins play silence.
    [[nodiscard]] bool begin_block(std::uint32_t frames) noexcept EVENFLOW_REALTIME;
    // Runs `slot` in this block, after the slots added before it: on its own
    // input, or, `chained`, on the output of the slot added just before.
    // `reset` has the plugin forget what it heard before, as after silence.
    void add_to_block(SandboxSlot slot, bool chained,
                      bool reset = false) noexcept EVENFLOW_REALTIME;
    // Tells the slot just added what the transport does in its frames, at most
    // transport_capacity of them in order, the first at frame 0. Without, it is told nothing.
    void tell_transport(std::span<const PluginTransport> transport) noexcept EVENFLOW_REALTIME;
    // Asks for outputs after the first of `slot`, right after add_to_block(): bit n of
    // `outputs` for number n of outputs(). Returns where they are once the block is done:
    // further_output() has the first of them there, the next one after it and so on.
    // Nothing if the block has no room for them.
    [[nodiscard]] std::optional<std::uint32_t> want_outputs(std::uint32_t outputs) noexcept
        EVENFLOW_REALTIME;
    // Where `slot`'s input goes for this block: `channel` 0 (left) or 1
    // (right), max_block_frames floats. Write the block's frames before
    // submit().
    [[nodiscard]] float* input(SandboxSlot slot, std::size_t channel) noexcept EVENFLOW_REALTIME;
    // Gives `slot` its sidechain for this block, after add_to_block(): where the sound goes,
    // as input(). Without this it hears silence there.
    [[nodiscard]] std::array<float*, 2> give_sidechain(SandboxSlot slot) noexcept
        EVENFLOW_REALTIME;
    // Adds an event for `slot` in this block, after add_to_block(). Events go
    // in order of their offset. False, adding nothing, if the slot already has
    // event_capacity events.
    bool add_event(SandboxSlot slot, const PluginEvent& event) noexcept EVENFLOW_REALTIME;
    // How many more events `slot` takes in this block.
    [[nodiscard]] std::uint32_t event_room(SandboxSlot slot) const noexcept EVENFLOW_REALTIME;
    // Hands the block over and wakes the Sandbox.
    void submit() noexcept EVENFLOW_REALTIME;
    // Waits up to `timeout` for the block handed over to be done. False if it
    // is not (the Sandbox is late; see begin_block()).
    [[nodiscard]] bool wait(std::chrono::nanoseconds timeout) noexcept EVENFLOW_REALTIME;
    // `slot`'s output in the block that is done: `channel` 0 or 1, as many
    // frames as the block.
    [[nodiscard]] const float* output(SandboxSlot slot, std::size_t channel) const noexcept
        EVENFLOW_REALTIME;

    // The notes that `slot`'s plugin said have ended, in the block that is done.
    static constexpr std::uint32_t ended_capacity = 256;
    [[nodiscard]] std::span<const EndedNote> ended_notes(SandboxSlot slot) const noexcept
        EVENFLOW_REALTIME;

    // What want_outputs() put at `place`, as output(), until the next submit(). Silence if
    // the plugin has no such output.
    [[nodiscard]] const float* further_output(std::uint32_t place,
                                              std::size_t channel) const noexcept
        EVENFLOW_REALTIME;

    // How many times the plugin in `slot` has begun to put out a signal that is not a
    // number, or infinite (SIG-5): each such block is silent and the plugin is reset,
    // and those that follow one another count as one. Only grows, whatever is loaded
    // in the slot, and wraps. As of the last block that is done.
    [[nodiscard]] std::uint32_t times_broken(SandboxSlot slot) const noexcept EVENFLOW_REALTIME;

    // A mark for the owner of the audio thread: whether it has said, as a
    // problem, that this Sandbox is late and has not caught up since. The
    // Sandbox does nothing with it.
    [[nodiscard]] bool late_reported() const noexcept EVENFLOW_REALTIME { return late_reported_; }
    void set_late_reported(bool reported) noexcept EVENFLOW_REALTIME { late_reported_ = reported; }

    // Says how a block of `seconds` went. A Sandbox that is late more than it is
    // on time, by max_late_seconds of blocks, has failed (PLG-12).
    void count_block(bool late, double seconds) noexcept EVENFLOW_REALTIME;

    // Internal: the memory the two processes share (sandbox_protocol.hpp).
    struct Shared;

private:
    // Sends the request already written into the shared memory and waits for
    // its answer; throws SandboxError if there is none in time or it failed.
    // The caller holds control_mutex_.
    void request(const char* what);
    // Unloads the slots unload() deferred. The caller holds control_mutex_.
    void unload_deferred_locked() noexcept;
    [[nodiscard]] SandboxSlot load_locked(PluginFormat format, const std::filesystem::path& file,
                                          const std::string& plugin_id, double sample_rate,
                                          std::uint32_t max_frames, bool sidechain);
    void activate_locked(SandboxSlot slot, double sample_rate, std::uint32_t max_frames,
                         bool sidechain);
    [[nodiscard]] std::vector<PluginParameter> parameters_locked(SandboxSlot slot);
    [[nodiscard]] std::vector<std::string> outputs_locked(SandboxSlot slot);
    [[nodiscard]] std::optional<std::string> save_state_locked(SandboxSlot slot);
    void load_state_locked(SandboxSlot slot, std::string_view state);
    // Writes the slot of a request, which holds a plugin, or throws SandboxError.
    void ask_of_locked(SandboxSlot slot);
    void write_title_locked(const std::string& title);
    // After a request: unloads what was deferred if no request is in flight.
    void unload_deferred() noexcept;
    [[nodiscard]] bool process_running() noexcept;

    SandboxOptions options_;
    ipc::SharedMemory memory_;
    Shared* shared_ = nullptr;
    ipc::CrossProcessSignal control_request_;
    ipc::CrossProcessSignal control_reply_;
    ipc::CrossProcessSignal block_request_;
    ipc::CrossProcessSignal block_done_;
    ipc::ChildProcess process_;
    // Requests go through the one control area of the shared memory, so one at
    // a time; it guards that area, used_ and last_request_.
    std::mutex control_mutex_;
    // Guards process_ (waitpid is not for several threads).
    std::mutex process_mutex_;
    // Slots unload() could not take control_mutex_ for.
    std::mutex deferred_mutex_;
    std::vector<std::uint32_t> deferred_unloads_;
    std::array<bool, slot_capacity> used_{};
    // Which load filled each slot, 0 for none, so that take_edits() can tell an
    // edit by the plugin that had the slot before. Set under control_mutex_.
    std::array<std::atomic<std::uint32_t>, slot_capacity> loads_{};
    std::array<std::atomic<bool>, slot_capacity> takes_sidechain_{}; // set as it is loaded
    std::array<std::atomic<bool>, slot_capacity> tunes_notes_{}; // the same
    std::array<std::atomic<ExpressionWay>, slot_capacity> expression_ways_{};
    std::uint32_t last_load_ = 0; // under control_mutex_
    std::uint64_t last_request_ = 0; // control threads, under control_mutex_
    std::uint64_t last_block_ = 0;   // audio thread: the last block handed over
    // Audio thread: how many of further_in_block the block has given out.
    std::uint32_t further_wanted_ = 0;
    bool late_reported_ = false;     // audio thread, see late_reported()
    double late_seconds_ = 0.0;      // audio thread, see count_block()
    std::atomic<bool> too_late_{false}; // set by the audio thread, never cleared
};

} // namespace evenflow::engine
