// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/plugin_locations.hpp>
#include <evenflow/app/plugin_scan_service.hpp>
#include <evenflow/engine/plugin_host.hpp>

#include <chrono>
#include <filesystem>
#include <optional>
#include <vector>

namespace evenflow::app {

// What the manager looks through and runs.
struct PluginManagerSetup {
    PluginPrograms programs;
    std::vector<engine::ScanFolder> folders;
    std::filesystem::path cache_file;
    std::chrono::milliseconds scan_timeout{30'000};
    // The longest a block waits for the Sandbox (PluginHosting::wait); tests
    // that run faster or slower than real time set it. Empty: the engine's own.
    std::optional<std::chrono::nanoseconds> sandbox_wait = std::nullopt;
    // Whether plugins load in the background (PluginHosting::loading, PLG-13).
    // Tests that need them loaded when update() returns set `blocking`.
    engine::PluginLoading loading = engine::PluginLoading::background;
    // How plugins are spread over Sandbox processes, and the plugins set to run
    // alone (PLG-10): the user's settings, which set_sandbox_options() changes.
    engine::SandboxMode sandbox_mode = engine::SandboxMode::shared;
    std::vector<engine::PluginKey> run_alone = {};
};

// Finds the plugins in the background and tells the engine where they are
// (PLG-1, PLG-3, PLG-13): start() begins a scan that never blocks the UI, and
// poll(), called regularly from the UI thread, takes the result when it is
// done and hands the plugins to PluginHost::set_hosting(). At its next poll the
// engine compiles the Project it holds again, so a Project that was opened
// before the scan finished plays its Instruments as soon as it does.
//
// The scan cannot keep the app from quitting: destroying the manager stops it
// (see PluginScanService). The engine must outlive the manager.
//
// UI thread only.
class PluginManager {
public:
    PluginManager(engine::PluginHost& host, PluginManagerSetup setup);

    // Begins the scan. Does nothing if one is running or has run.
    void start();
    // Looks again, in the background, in `folders` (PLG-1, PLG-3): the same
    // scan as start(), over the folders as they are now. A `clean` rescan
    // drops the cache first and scans every file again. Until it lands the
    // catalog keeps what the last scan found, so the pickers do not empty; when
    // it lands the catalog is replaced and the engine compiles the Project
    // again. A plugin the Project uses that the rescan no longer finds stays
    // loaded and keeps playing (PluginHost keeps its instances): only the
    // catalog stops listing it, and it is then shown as not found. Returns
    // false, doing nothing, while a scan runs or when there is no scanner.
    bool rescan(std::vector<engine::ScanFolder> folders, bool clean);
    // Stops a scan that runs, at once, without waiting for it.
    void cancel() noexcept { service_.cancel(); }
    // Takes a finished scan, if there is one. Returns true if it did, which
    // is when the catalog and the engine's hosting changed.
    bool poll();

    // How plugins are spread over Sandboxes, and which are set to run alone
    // (PLG-10). Plugins that load from now on go where this says; instances
    // already loaded stay in the Sandbox they are in until the Project is opened
    // again. Once a scan has landed it goes to the engine at once.
    void set_sandbox_options(engine::SandboxMode mode, std::vector<engine::PluginKey> run_alone);

    [[nodiscard]] const PluginCatalog& catalog() const noexcept { return catalog_; }
    // Whether the scan is still running.
    [[nodiscard]] bool scanning() const noexcept { return service_.busy(); }

private:
    [[nodiscard]] engine::PluginHosting hosting() const;
    [[nodiscard]] bool scanner_there() const;
    void begin(bool clean);

    engine::PluginHost& host_;
    PluginManagerSetup setup_;
    PluginCatalog catalog_;
    bool started_ = false;
    bool sandbox_there_ = true;
    PluginScanService service_; // last: stopped and joined first
};

} // namespace evenflow::app
