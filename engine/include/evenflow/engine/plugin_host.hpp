// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// How the engine runs the plugins in a Project: in one shared Sandbox
// process (ADR 0005, PLG-11), one instance for each plugin of the Project
// last compiled, loaded on the UI thread before the graph that plays it is
// handed over (PLG-13).

#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/sandbox.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::engine {

// Where the engine finds the plugins a Project uses, and how it runs them.
struct PluginHosting {
    // The Sandbox program, started when the first plugin loads. Empty: there
    // is none, and every plugin is missing.
    std::filesystem::path sandbox;
    // The plugins the scan found (PLG-1). A plugin loads from the file of the
    // one with its format and id; with none, it is missing (PLG-50).
    std::vector<PluginInfo> plugins;
    // The longest the audio thread waits for the Sandbox in a block. Without
    // one, half the block's duration (proposed): a late Sandbox then still
    // leaves half the block for the rest of the Project.
    std::optional<std::chrono::nanoseconds> wait;
};

// One plugin instance in the Sandbox. The render graphs that play it hold it,
// and so does the PluginHost while the Project has it; it is unloaded when
// the last of them lets go, which is always on the UI thread.
class HostedPlugin {
public:
    HostedPlugin(std::shared_ptr<Sandbox> sandbox, SandboxSlot slot, double sample_rate,
                 std::uint32_t max_frames) noexcept;
    ~HostedPlugin();
    HostedPlugin(const HostedPlugin&) = delete;
    HostedPlugin& operator=(const HostedPlugin&) = delete;
    HostedPlugin(HostedPlugin&&) = delete;
    HostedPlugin& operator=(HostedPlugin&&) = delete;

    [[nodiscard]] Sandbox& sandbox() const noexcept { return *sandbox_; }
    [[nodiscard]] SandboxSlot slot() const noexcept { return slot_; }
    // Tells this instance from every other the process has made, including one
    // that took the slot of an unloaded plugin.
    [[nodiscard]] std::uint64_t serial() const noexcept { return serial_; }

private:
    friend class PluginHost;

    std::shared_ptr<Sandbox> sandbox_;
    SandboxSlot slot_;
    std::uint64_t serial_;
    // What it is activated for.
    double sample_rate_;
    std::uint32_t max_frames_;
};

// The engine's plugin instances (used inside Engine; UI thread only).
class PluginHost {
public:
    // New settings. Plugins that could not load are tried again at the next
    // compile; instances already loaded stay.
    void set_hosting(PluginHosting hosting);
    [[nodiscard]] const PluginHosting& hosting() const noexcept { return hosting_; }

    // A compile for blocks of up to `max_frames` frames at `sample_rate`
    // begins: resolve() each plugin it plays, then end_compile().
    void begin_compile(double sample_rate, std::uint32_t max_frames) noexcept;
    // The instance that plays `device`: the one it had, activated again if
    // the rate or block size changed, or a new one. Null if the plugin is not
    // installed or will not load (PLG-50), and before the engine has a rate.
    [[nodiscard]] std::shared_ptr<HostedPlugin> resolve(const PluginDevice& device);
    // Lets go of the instances of plugins the compile did not resolve: each
    // unloads once no graph holds it either.
    void end_compile() noexcept;
    // The instance that plays `device` as of the last compile; null if it has
    // none (it is not in the Project, not installed or would not load).
    [[nodiscard]] std::shared_ptr<HostedPlugin> find(DeviceId device) const;
    // The devices of the last compile that cannot play: not installed, or
    // would not load (PLG-50).
    [[nodiscard]] std::vector<DeviceId> missing() const;

private:
    struct Entry {
        DeviceId id{};
        std::string plugin_id;
        std::shared_ptr<HostedPlugin> plugin; // null: it did not load
        bool used = false;
    };

    std::shared_ptr<HostedPlugin> load(const PluginDevice& device);

    PluginHosting hosting_;
    std::shared_ptr<Sandbox> sandbox_;
    bool sandbox_failed_ = false;
    std::vector<Entry> entries_;
    double sample_rate_ = 0.0;
    std::uint32_t max_frames_ = 0;
};

} // namespace evenflow::engine
