// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// How the engine runs the plugins in a Project: in Sandbox processes (ADR
// 0005, PLG-10, PLG-11), one instance for each plugin of the Project last
// compiled. Which Sandbox an instance goes to follows the Sandbox mode: one for
// all of them (the default), one for each vendor, or one for each instance; and
// a plugin set to run alone gets a Sandbox for each of its instances, in any
// mode. A Sandbox with no plugins left ends. A plugin loads on a thread of its own, off the audio thread
// and the UI thread (PLG-13): until it is ready the render graph plays its
// place in the chain as a pass-through, and the engine compiles the Project
// again, handing over a graph that runs it, once it is.

#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/plugin_parameters.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/sandbox.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evenflow::engine {

// Where a plugin loads (PLG-13).
enum class PluginLoading : std::uint8_t {
    // On a thread of its own: Engine::update() returns at once, and the engine
    // hands over the graph that runs the plugin once it is ready (see
    // Engine::poll_plugins()). The default.
    background,
    // Engine::update() waits for every plugin to load, so the graph it hands
    // over runs them all. For a program that renders at once, and for tests.
    blocking,
};

// How plugins are spread over Sandbox processes (PLG-10).
enum class SandboxMode : std::uint8_t {
    // One Sandbox runs every plugin. The default: each extra process adds a
    // cross-process round trip to the block (ADR 0005).
    shared,
    // One Sandbox for each vendor the scan found (PluginInfo::vendor); plugins
    // with no vendor share one.
    by_vendor,
    // One Sandbox for each plugin instance.
    each_alone,
};

// The word a mode is stored as ("shared", "by_vendor", "each_alone"), and back.
[[nodiscard]] std::string_view sandbox_mode_word(SandboxMode mode) noexcept;
[[nodiscard]] std::optional<SandboxMode> sandbox_mode_from_word(std::string_view word) noexcept;

// A plugin by its identity: its format and id (the scan's PluginInfo).
struct PluginKey {
    PluginFormat format = PluginFormat::clap;
    std::string id;

    friend bool operator==(const PluginKey&, const PluginKey&) = default;
};

// Where the engine finds the plugins a Project uses, and how it runs them.
struct PluginHosting {
    // The Sandbox program, started when the first plugin loads. Empty: there
    // is none, and every plugin is missing.
    std::filesystem::path sandbox;
    // The plugins the scan found (PLG-1). A plugin loads from the file of the
    // one with its format and id; with none, it is missing (PLG-50).
    std::vector<PluginInfo> plugins;
    // How long the audio thread waits for its Sandboxes in a block, all together.
    // Without one, half the block's duration (proposed). If a Sandbox is late,
    // plugins whose turn comes after it are waited for half as long again, so a
    // quarter of the block is still left for the rest of the Project.
    std::optional<std::chrono::nanoseconds> wait;
    PluginLoading loading = PluginLoading::background;
    // They are told that they do not run in real time (EXP-14).
    bool offline = false;
    // How plugins are spread over Sandboxes, and the plugins set to run alone
    // on top of that (PLG-10). Plugins that load from now on go where this says;
    // an instance already loaded stays in the Sandbox it is in.
    SandboxMode sandbox_mode = SandboxMode::shared;
    std::vector<PluginKey> run_alone = {};
};


// One plugin instance in the Sandbox. The render graphs that play it hold it,
// and so does the PluginHost while the Project has it; it is unloaded when
// the last of them lets go, which is always on the UI thread.
class HostedPlugin {
public:
    // `parameters` is what the plugin publishes, with the values it has, and `outputs`
    // the names of its outputs after the first. `sidechain` is what it was loaded with.
    HostedPlugin(std::shared_ptr<Sandbox> sandbox, SandboxSlot slot, double sample_rate,
                 std::uint32_t max_frames, const std::vector<PluginParameter>& parameters,
                 std::vector<std::string> outputs, bool sidechain = false);
    ~HostedPlugin();
    HostedPlugin(const HostedPlugin&) = delete;
    HostedPlugin& operator=(const HostedPlugin&) = delete;
    HostedPlugin(HostedPlugin&&) = delete;
    HostedPlugin& operator=(HostedPlugin&&) = delete;

    [[nodiscard]] Sandbox& sandbox() const noexcept { return *sandbox_; }
    [[nodiscard]] SandboxSlot slot() const noexcept { return slot_; }
    [[nodiscard]] PluginParameters& parameters() noexcept { return parameters_; }
    [[nodiscard]] const PluginParameters& parameters() const noexcept { return parameters_; }
    [[nodiscard]] const std::vector<std::string>& outputs() const noexcept { return outputs_; }
    // Whether it has an input for a sidechain (SIDE-1).
    [[nodiscard]] bool takes_sidechain() const noexcept EVENFLOW_REALTIME
    {
        return takes_sidechain_;
    }
    [[nodiscard]] bool tunes_notes() const noexcept { return tunes_notes_; }
    [[nodiscard]] ExpressionWay expression_way() const noexcept { return expression_way_; }

    // ---- Audio thread ----

    // Whether it began to put out a broken signal since the last call (SIG-5): see
    // Sandbox::times_broken().
    [[nodiscard]] bool take_broken() noexcept EVENFLOW_REALTIME;
    // Has it forget what it heard, with the next block it gets: what puts it into a
    // block asks take_reset() whether to.
    void reset() noexcept EVENFLOW_REALTIME { reset_wanted_ = true; }
    [[nodiscard]] bool take_reset() noexcept EVENFLOW_REALTIME
    {
        return std::exchange(reset_wanted_, false);
    }

private:
    friend class PluginHost;

    std::shared_ptr<Sandbox> sandbox_;
    SandboxSlot slot_;
    // What it is activated for.
    double sample_rate_;
    std::uint32_t max_frames_;
    bool sidechain_;
    bool takes_sidechain_;
    bool tunes_notes_;
    ExpressionWay expression_way_;
    PluginParameters parameters_;
    std::vector<std::string> outputs_;
    // Audio thread.
    std::uint32_t times_broken_;
    bool reset_wanted_ = false;
};

// What a graph finds for a plugin of a chain: its instance, or none if it
// cannot play (not installed, or it would not load: PLG-50), or that it is
// still loading, so the graph leaves it out of the chain for now (PLG-13).
struct ResolvedPlugin {
    std::shared_ptr<HostedPlugin> plugin;
    bool loading = false;
    // What the instance reports, in frames (PLG-40); 0 without one. One that
    // crashed counts as it did before, so the rest stays in time.
    std::uint32_t latency = 0;
    // It has no instance because its Sandbox failed (PLG-12).
    bool crashed = false;
};

// What the plugin of a device did to one of its own parameters.
struct DevicePluginEdit {
    DeviceId device{};
    PluginEdit edit{};
    // The parameter's value before a value came.
    double before = 0.0;

    friend bool operator==(const DevicePluginEdit&, const DevicePluginEdit&) = default;
};

// A crashed plugin to load again (PLG-12), and where it finds its state: the
// first `<folder>/<device id>.bin` that exists. Without folders, where every
// plugin of the Project does.
struct PluginReload {
    DeviceId device{};
    std::vector<std::filesystem::path> state_folders{};
};

// What PluginHost::state() found.
struct PluginStateAnswer {
    // None if there is none to give.
    std::optional<std::string> state{};
    // There is one, but the Sandbox did not answer.
    bool unreadable = false;
};

// The two states of a plugin (DEV-1): the one it is in, and the other; each in the form
// that PluginHost::state() gives, and none if there is none to give.
struct PluginStates {
    std::optional<std::string> present{};
    std::optional<std::string> other{};

    friend bool operator==(const PluginStates&, const PluginStates&) = default;
};

// The plugins of the Project its Engine plays (Engine::plugins()). UI thread only.
//
// The Engine asks it for the instances when it compiles the Project. A plugin is
// named by its device, and what is said of the devices is as of the last compile,
// but for crashes and finished loads, which Engine::poll_plugins() notices.
class PluginHost {
public:
    PluginHost();
    // Waits for the load in progress, if any; the ones not begun are dropped.
    ~PluginHost();
    PluginHost(const PluginHost&) = delete;
    PluginHost& operator=(const PluginHost&) = delete;

    // ---- What loads, and from where ----

    // Where the plugins are, how they are run, and how long a block waits for them
    // (PLG-11). It counts from the next compile, which Engine::poll_plugins() makes:
    // plugins that could not load are tried again; instances already loaded stay,
    // and crashed ones stay crashed.
    void set_hosting(PluginHosting hosting);
    [[nodiscard]] const PluginHosting& hosting() const noexcept { return hosting_; }

    // Where a plugin that loads finds its state file (PRJ-13): the first of
    // `<folder>/<device id>.bin`, in order, that exists. A plugin with none
    // loads with its defaults. Empty (the default): the `state` folder of the
    // Project's own folder. Applies to loads that begin from now on; a recovery
    // copy's state is read first from `autosave/state` (PRJ-22).
    void set_state_folders(std::vector<std::filesystem::path> folders);

    // The states that the device's plugin has from the start, in place of a file's: for a
    // copy of another (PRJ-42), which has no file until the Project is saved. `in_b` is
    // PluginDevice::in_b of the copy. They hold for every load from now on, as after an
    // undo and a redo, and state() brings the one it is in up to date.
    void start_with(DeviceId device, PluginStates states, bool in_b = false);

    // The next Engine::update() is for a different Project: lets go of every
    // instance and load in progress, so each plugin of the new one loads afresh,
    // with its own state. (Without it, an instance of the same plugin under the
    // same device id would carry on into the new Project.) Instances unload once
    // no graph holds them either.
    void forget() noexcept;

    // Loads crashed plugins again, each with its state file (PLG-12), into a
    // Sandbox that runs, from the next compile, which Engine::poll_plugins() makes.
    // One that has not crashed is left as it is. Returns whether any is reloaded.
    bool reload(std::vector<PluginReload> plugins);

    // ---- How they are ----

    // Whether any is still loading, and which (PLG-13): their place in the chain
    // passes audio through until they are ready.
    [[nodiscard]] bool loading() const noexcept;
    [[nodiscard]] std::vector<DeviceId> loading_devices() const;
    // Those that cannot play: not installed, or would not load (PLG-50); not those
    // still loading, nor those that crashed. Empty before Engine::prepare(): nothing
    // has been loaded yet. missing_plugin problems say the same when it happens;
    // this says whether it is still so.
    [[nodiscard]] std::vector<DeviceId> missing() const;
    // Those that crashed (PLG-12): every one that was in a Sandbox that ended, or
    // that missed its deadline again and again (Sandbox::count_block()). Each plays
    // silence until it is reloaded or leaves the Project.
    [[nodiscard]] std::vector<DeviceId> crashed() const;
    // Those in the middle of a block. If one is late, or its Sandbox has ended, they are what
    // it waits for (EXP-14); before poll_plugins(), after which they are crashed().
    [[nodiscard]] std::vector<DeviceId> running_now() const;
    // Those that loaded but whose state file could not be read, or that refused it
    // (PRJ-13): each is at its defaults. So until the device leaves the Project or
    // the Project is replaced.
    [[nodiscard]] std::vector<DeviceId> state_refused() const;
    [[nodiscard]] bool state_refused(DeviceId device) const;
    // The process ids of the Sandboxes that hold a plugin, each once, in no
    // particular order (PLG-10): with the mode, one for the lot, one for each
    // vendor, or one for each instance. Only plugins that finished loading count.
    [[nodiscard]] std::vector<std::int64_t> sandbox_processes() const;

    // ---- One plugin ----

    // Its state as it is now, for a Save (PRJ-13): the plugin's own opaque bytes,
    // with the values the user set of the parameters that modulation moves by their
    // value. There is none if the device is missing or still loading, its state was
    // refused when it loaded (what is on disk is then left alone), or the plugin has
    // no state. For one that is to start_with() a state and has not loaded, it is that.
    // A round trip to the Sandbox. A parameter value just set shows once
    // the plugin has run the block it went with.
    [[nodiscard]] PluginStateAnswer state(DeviceId device);
    // What a copy of the device is to start_with(): its state(), or if it gives none, what
    // its file holds; and the other state from where that is.
    [[nodiscard]] PluginStates states_to_copy(DeviceId device);
    // The one of its two states that it is not in, for a Save: none if that is as its file
    // has it, or was never different.
    //
    // It goes from one to the other by the next compile after PluginDevice::in_b changed.
    // The other state then loads into another instance, and until that is ready the one
    // there plays on, in the state it is in (DEV-1), but takes no parameters. Its editor closes:
    // editors_to_reopen().
    [[nodiscard]] std::optional<std::string> other_state(DeviceId device) const;
    // Makes the other state the same as the one it is in. False if it has none to give.
    bool copy_to_other_state(DeviceId device);
    // For undo and redo (PRJ-30). Sets a parameter in the state A or B in which it was
    // changed: at once if the plugin is in that, otherwise as soon as it has loaded it. A
    // Save before that has the value too.
    void restore_parameter(DeviceId device, bool in_b, std::uint32_t parameter, double value);
    // Makes the state A or B what `state` is. If the plugin is in that one, it is only done
    // with `reload`: the next compile then loads it, as when it goes to its other state.
    // Returns whether it was done.
    bool restore_state(DeviceId device, bool in_b, std::optional<std::string> state, bool reload);
    // Those whose editor was open when they went to their other state, and which are ready
    // for it to open again. Each is told once.
    [[nodiscard]] std::vector<DeviceId> editors_to_reopen();

    // The parameters it publishes, hidden and read-only ones included, with their
    // current values (PLG-20); empty if the device has no plugin loaded, or the
    // Sandbox does not answer. A round trip to the Sandbox. A value just set shows
    // once the plugin has run the block it went with.
    [[nodiscard]] std::vector<PluginParameter> parameters(DeviceId device);
    // The names of its further audio outputs (PLG-60), by PluginOutput::number from 1 on;
    // empty if it has none, or the device has no plugin loaded. Does not ask the Sandbox.
    [[nodiscard]] std::vector<std::string> outputs(DeviceId device) const;
    // Whether it has an input for a sidechain (SIDE-1); false if the device has no plugin
    // loaded. Does not ask the Sandbox.
    [[nodiscard]] bool takes_sidechain(DeviceId device) const;
    // Whether it is loaded and plays single notes at pitches between two keys (SCL-5); none
    // if it is not loaded.
    [[nodiscard]] std::optional<bool> tunes_notes(DeviceId device) const;
    // How it is told the expression of single notes (MPE-5); the same.
    [[nodiscard]] std::optional<ExpressionWay> expression_way(DeviceId device) const;
    // One of them as the engine knows it, its value the one last set, here or (as
    // of take_edits()) in the plugin's editor; none if the device has no plugin
    // loaded, or the plugin no such parameter. Does not ask the Sandbox.
    [[nodiscard]] std::optional<PluginParameter> parameter(DeviceId device,
                                                           std::uint32_t parameter) const;
    // Sets the plain value of one (PLG-20), in the plugin's own range. It reaches the
    // plugin as a parameter event on the first frame of the next block it runs
    // (PLG-23). Never blocks or allocates. Several values for one parameter before a
    // block are sent as the last. False, doing nothing, if the device has no plugin
    // loaded, or the plugin no such parameter.
    bool set_parameter(DeviceId device, std::uint32_t parameter, double value) noexcept;
    // Takes over the values the plugins gave their own parameters, as when the user
    // moves a control in a plugin's editor (PLG-22), and returns what the plugins did
    // since the last call, in the order each did it: gestures and the values that were
    // news. Call it regularly; it does not wait for a Sandbox.
    [[nodiscard]] std::vector<DevicePluginEdit> take_edits();

    // Opens its editor in a floating window titled `title`, or brings the one it has
    // to the front (PLG-30). `owner` is as in Sandbox::open_editor(). It waits for the
    // plugin. Throws SandboxError, saying why: the plugin has no editor, or none is
    // loaded.
    void open_editor(DeviceId device, const std::string& title, std::uint64_t owner = 0);
    // Closes it, or gives it another title; nothing without one. Throw SandboxError
    // if the Sandbox does not answer.
    void close_editor(DeviceId device);
    void title_editor(DeviceId device, const std::string& title);
    // The plugins with their editor open, shown or hidden, and which it is. The user
    // may close one at any time. Neither waits for a Sandbox.
    [[nodiscard]] std::vector<DeviceId> editors() const;
    [[nodiscard]] PluginEditorState editor_state(DeviceId device) const;
    // Shows all of those, or hides them for later. Throws SandboxError as above.
    void show_editors(bool show);

private:
    // Compiling the Project is the Engine's part.
    friend class Engine;

    // A compile for blocks of up to `max_frames` frames at `sample_rate` begins:
    // resolve() each plugin it plays, then end_compile(). `own_states` is the state
    // folder of the Project itself.
    void begin_compile(std::filesystem::path own_states, double sample_rate,
                       std::uint32_t max_frames);
    // The instance that plays `device`: the one it had, activated again if
    // the rate or block size changed, or a new one. A new one starts loading
    // (PLG-13) and is reported as loading until it is ready (it is not, if the
    // hosting loads in the `blocking` way). No instance and not loading: the
    // plugin is not installed or will not load (PLG-50), and before the engine
    // has a rate.
    [[nodiscard]] ResolvedPlugin resolve(const PluginDevice& device);
    // Lets go of the instances of plugins the compile did not resolve: each
    // unloads once no graph holds it either.
    void end_compile() noexcept;
    // A device waits for each block, which lasts so long (Sandbox::play_in_time()), or for
    // none: 0.
    void play_in_time(std::chrono::nanoseconds block) noexcept;
    // Takes in what happened in the Sandboxes since the last call: what each load
    // that finished made is now the instance of its device (or, if it failed, its
    // device is missing), and a plugin may report another latency than the one
    // resolve() gave (LAT-2). The plugins of a Sandbox that failed
    // (Sandbox::failed()) are crashed from then on, and what is left of it is
    // ended. True if there was any of it, or the hosting was set or a reload asked
    // for, since the last compile: the Project is to be compiled again.
    [[nodiscard]] bool collect_changes();

    // The instance that plays `device` as of the last compile; null if it has
    // none (it is not in the Project, not installed, would not load or is still
    // loading).
    [[nodiscard]] std::shared_ptr<HostedPlugin> find(DeviceId device) const;

    // A load in progress on the loader thread.
    struct LoadJob {
        std::atomic<bool> done{false};
        std::shared_ptr<HostedPlugin> result; // written before `done`
        bool state_refused = false;           // written before `done`
        bool crashed = false;                 // written before `done`: the Sandbox failed
    };
    // A Sandbox, started by the first load into it, which runs on the loader
    // thread, so the UI thread never waits for the process to start.
    struct SandboxCell {
        std::mutex mutex;
        std::shared_ptr<Sandbox> sandbox;
        bool failed = false;
    };
    // The cell that groups the plugins sharing a Sandbox (PLG-10): `key` says
    // which (see cell_for()).
    struct CellEntry {
        std::string key;
        std::shared_ptr<SandboxCell> cell;
    };
    // States A and B of a device, which need not be in the Project, where they are not as
    // a file has them.
    struct HeldStates {
        DeviceId id{};
        bool in_b = false;
        std::array<std::optional<std::string>, 2> states{};
    };
    std::vector<HeldStates> held_states_;

    struct Entry {
        DeviceId id{};
        PluginFormat format = PluginFormat::clap;
        std::string plugin_id;
        std::shared_ptr<HostedPlugin> plugin; // null: it did not load, or is loading
        // Set while it loads: also beside a `plugin`, which plays on in its other state.
        std::shared_ptr<LoadJob> job;
        bool in_b = false;        // the state it is in, or is to be in once it has loaded
        bool plugin_in_b = false; // the one `plugin` is in
        bool restate = false; // its state is to be loaded again: restore_state()
        bool reopen_editor = false;
        [[nodiscard]] bool switching() const noexcept
        {
            return plugin != nullptr && (in_b != plugin_in_b || restate);
        }
        std::shared_ptr<SandboxCell> cell;    // the Sandbox it loads into or is in
        bool state_refused = false;
        bool used = false;
        std::uint32_t latency = 0; // as resolve() gave it
        // Its Sandbox failed (PLG-12): `plugin` is null until it is reloaded.
        bool crashed = false;
        // To be loaded again by the next compile (reload()); until then it is crashed.
        bool reload = false;
        // Where that reads the state, if not in state_folders_.
        std::vector<std::filesystem::path> reload_folders{};
    };

    [[nodiscard]] const HeldStates* held_states(DeviceId device) const noexcept;
    HeldStates& hold_states(DeviceId device, bool in_b);
    // Values that a state is to have once it has loaded: restore_parameter().
    struct WaitingValue {
        DeviceId id{};
        bool in_b = false;
        ParameterValue value{};
    };
    std::vector<WaitingValue> waiting_;
    // `state`, A or B of the device, with those.
    [[nodiscard]] std::optional<std::string> with_waiting(std::optional<std::string> state,
                                                          DeviceId device, bool in_b) const;
    // Its editor closes, to open again with the instance that is to come.
    void close_for_reload(Entry& entry);
    [[nodiscard]] bool is_in(DeviceId device, bool in_b) const noexcept;
    // One of its states as it is held, or else as its file has it.
    [[nodiscard]] std::optional<std::string> kept_state(DeviceId device, bool in_b) const;
    [[nodiscard]] std::vector<std::filesystem::path> state_folders() const;
    // The device is to be in its other state: loads that, beside the instance there is.
    void switch_state(Entry& entry, const PluginDevice& device);
    // Starts loading the plugin of `entry`, and in the `blocking` way waits for it.
    void load(Entry& entry, const PluginDevice& device);
    // Takes what the load that is done made.
    void finish_load(Entry& entry);
    // The Sandbox of `entry` failed: it has no instance now, and no plugin goes
    // into that Sandbox any more.
    void mark_crashed(Entry& entry) noexcept;

    // Starts loading `device` as of the settings now; false if it can never
    // load (not installed...), in which case it is missing.
    std::shared_ptr<LoadJob> start_load(Entry& entry, const PluginDevice& device);
    // The cell the instance of `device` of `plugin` goes in, as of the mode now
    // (made if there is none yet).
    std::shared_ptr<SandboxCell> cell_for(const PluginInfo& plugin, DeviceId device);
    // Lets go of the cells no plugin loaded or loading uses, so their
    // Sandboxes end once no graph runs a plugin in them either.
    void prune_cells();

    PluginHosting hosting_;
    // Set by set_hosting(): the next compile tries again what could not load.
    bool hosting_changed_ = false;
    // Something a compile has not taken in yet.
    bool changed_ = false;
    std::vector<std::filesystem::path> state_folders_;
    std::filesystem::path own_states_; // the Project's, for when there are none
    std::vector<CellEntry> cells_;
    std::vector<Entry> entries_;
    double sample_rate_ = 0.0;
    std::uint32_t max_frames_ = 0;
    std::chrono::nanoseconds block_time_{};
    // Last: it ends before anything the loads use.
    std::unique_ptr<BackgroundWorker> loader_;
};

} // namespace evenflow::engine
