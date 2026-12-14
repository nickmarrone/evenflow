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
    // `parameters` is what the plugin publishes, with the values it has.
    HostedPlugin(std::shared_ptr<Sandbox> sandbox, SandboxSlot slot, double sample_rate,
                 std::uint32_t max_frames, const std::vector<PluginParameter>& parameters);
    ~HostedPlugin();
    HostedPlugin(const HostedPlugin&) = delete;
    HostedPlugin& operator=(const HostedPlugin&) = delete;
    HostedPlugin(HostedPlugin&&) = delete;
    HostedPlugin& operator=(HostedPlugin&&) = delete;

    [[nodiscard]] Sandbox& sandbox() const noexcept { return *sandbox_; }
    [[nodiscard]] SandboxSlot slot() const noexcept { return slot_; }
    [[nodiscard]] PluginParameters& parameters() noexcept { return parameters_; }
    [[nodiscard]] const PluginParameters& parameters() const noexcept { return parameters_; }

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
    PluginParameters parameters_;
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

    friend bool operator==(const DevicePluginEdit&, const DevicePluginEdit&) = default;
};

// A crashed plugin to load again (PLG-12), and where it finds its state: the
// first `<folder>/<device id>.bin` that exists. Without folders, where every
// plugin of the Project does.
struct PluginReload {
    DeviceId device{};
    std::vector<std::filesystem::path> state_folders{};
};

// The engine's plugin instances (used inside Engine; UI thread only).
class PluginHost {
public:
    PluginHost();
    // Waits for the load in progress, if any; the ones not begun are dropped.
    ~PluginHost();
    PluginHost(const PluginHost&) = delete;
    PluginHost& operator=(const PluginHost&) = delete;

    // New settings. Plugins that could not load are tried again at the next
    // compile; instances already loaded stay, and crashed ones stay crashed.
    void set_hosting(PluginHosting hosting);
    [[nodiscard]] const PluginHosting& hosting() const noexcept { return hosting_; }

    // Where a plugin that loads finds its state file (PRJ-13): the first of
    // `<folder>/<device id>.bin`, in order, that exists. A plugin with none
    // loads with its defaults. Applies to loads that begin from now on.
    void set_state_folders(std::vector<std::filesystem::path> folders);
    // Lets go of every instance and load in progress, so the next compile
    // loads each plugin of a different Project afresh, with its own state.
    // Instances unload once no graph holds them either.
    void forget() noexcept;
    // Devices whose plugin loaded but whose state file could not be read, or
    // was refused by the plugin: the plugin is at its defaults (PRJ-13).
    // Flagged until the device leaves the Project or the Project is replaced.
    [[nodiscard]] std::vector<DeviceId> state_refused() const;
    [[nodiscard]] bool state_refused(DeviceId device) const;

    // A compile for blocks of up to `max_frames` frames at `sample_rate`
    // begins: resolve() each plugin it plays, then end_compile().
    void begin_compile(double sample_rate, std::uint32_t max_frames) noexcept;
    // The instance that plays `device`: the one it had, activated again if
    // the rate or block size changed, or a new one. A new one starts loading
    // (PLG-13) and is reported as loading until it is ready (it is not, if the
    // hosting loads in the `blocking` way). No instance and not loading: the
    // plugin is not installed or will not load (PLG-50), and before the engine
    // has a rate.
    [[nodiscard]] ResolvedPlugin resolve(const PluginDevice& device);
    // Takes in what happened in the Sandboxes since the last call: what each load
    // that finished made is now the instance of its device (or, if it failed, its
    // device is missing), and a plugin may report another latency than the one
    // resolve() gave (LAT-2). The plugins of a Sandbox that failed
    // (Sandbox::failed()) are crashed from then on, and what is left of it is
    // ended. True if there was any of it, which is when the Project is to be
    // compiled again.
    [[nodiscard]] bool collect_changes();
    // What the plugins did to their own parameters since the last call, in order
    // for each (PLG-22), after taking over the values (PluginParameters::follow()).
    // Of those, only the news.
    [[nodiscard]] std::vector<DevicePluginEdit> take_edits();
    // The devices whose plugin has its editor open, shown or hidden (PLG-30).
    [[nodiscard]] std::vector<DeviceId> editors() const;
    // Shows or hides them all. Throws SandboxError.
    void show_editors(bool show);
    // The devices whose plugin crashed (PLG-12): each lost its instance because
    // its Sandbox failed, its own doing or not, and has none until reloaded.
    [[nodiscard]] std::vector<DeviceId> crashed() const;
    // The next compile loads a crashed plugin again, into a Sandbox that runs.
    // False if the device has none.
    bool reload(PluginReload plugin);
    // Whether any device is still loading, and which.
    [[nodiscard]] bool loading() const noexcept;
    [[nodiscard]] std::vector<DeviceId> loading_devices() const;
    // Lets go of the instances of plugins the compile did not resolve: each
    // unloads once no graph holds it either.
    void end_compile() noexcept;
    // The instance that plays `device` as of the last compile; null if it has
    // none (it is not in the Project, not installed, would not load or is still
    // loading).
    [[nodiscard]] std::shared_ptr<HostedPlugin> find(DeviceId device) const;
    // The devices of the last compile that cannot play: not installed, or
    // would not load (PLG-50); not those still loading, nor those that crashed.
    [[nodiscard]] std::vector<DeviceId> missing() const;
    // The process ids of the Sandboxes that hold a plugin of the last compile,
    // each once, in no particular order: with the mode, one for the lot, one for
    // each vendor, or one for each instance (PLG-10).
    [[nodiscard]] std::vector<std::int64_t> sandbox_processes() const;

private:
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
    struct Entry {
        DeviceId id{};
        PluginFormat format = PluginFormat::clap;
        std::string plugin_id;
        std::shared_ptr<HostedPlugin> plugin; // null: it did not load, or is loading
        std::shared_ptr<LoadJob> job;         // set while it loads
        std::shared_ptr<SandboxCell> cell;    // the Sandbox it loads into or is in
        bool state_refused = false;
        bool used = false;
        std::uint32_t latency = 0; // as resolve() gave it
        // Its Sandbox failed (PLG-12): `plugin` is null until it is reloaded.
        bool crashed = false;
        // To be loaded again by the next compile (reload()).
        bool reload = false;
        // Where that reads the state, if not in state_folders_.
        std::vector<std::filesystem::path> reload_folders{};
    };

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
    std::vector<std::filesystem::path> state_folders_;
    std::vector<CellEntry> cells_;
    std::vector<Entry> entries_;
    double sample_rate_ = 0.0;
    std::uint32_t max_frames_ = 0;
    // Last: it ends before anything the loads use.
    std::unique_ptr<BackgroundWorker> loader_;
};

} // namespace evenflow::engine
