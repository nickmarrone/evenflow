// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/plugin_scan.hpp>

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace evenflow::app {

// What a background scan looks through and with (PLG-1, PLG-3).
struct PluginScanSetup {
    std::vector<engine::ScanFolder> folders;
    // The scanner program (PLG-2).
    std::filesystem::path scanner;
    // Where the cache is read from before the scan and written to after it.
    std::filesystem::path cache_file;
    // How long one file may take to scan before it is killed.
    std::chrono::milliseconds timeout{30'000};
    // A clean rescan (PLG-3): the cache is dropped before the scan, so every
    // file is scanned again, the ones disabled for crashing included. What the
    // scan finds is cached as usual.
    bool clean = false;
};

struct PluginScanResult {
    engine::ScanReport report;
    // The scan was stopped before it was done; `report` holds what it had.
    bool cancelled = false;
    // Empty, or why the cache could not be saved or the scan itself failed.
    std::string error;
};

// Runs one scan of the plugin folders on a thread of its own, so the window
// never waits for it (PLG-2). The thread touches nothing but its own state: it
// hands the result over to be taken by the UI thread with take_result(), so
// the result may arrive after anything the UI did meanwhile, such as opening
// another Project, and no callback runs on the wrong thread or after the
// service is gone.
//
// Destroying the service, or cancel(), stops the scan at once: the scanner
// process that is running is killed, even when a plugin hangs in it, and
// nothing is held against that plugin. The destructor waits for the thread,
// which is then prompt.
//
// UI thread only.
class PluginScanService {
public:
    PluginScanService();
    ~PluginScanService();

    PluginScanService(const PluginScanService&) = delete;
    PluginScanService& operator=(const PluginScanService&) = delete;
    PluginScanService(PluginScanService&&) = delete;
    PluginScanService& operator=(PluginScanService&&) = delete;

    // Begins a scan and returns at once. Does nothing while a scan runs or
    // its result is waiting to be taken.
    void start(PluginScanSetup setup);
    // Asks a running scan to stop and returns at once.
    void cancel() noexcept;
    // Whether a scan runs, or has finished and its result is not taken yet.
    [[nodiscard]] bool busy() const noexcept;
    // The result of a finished scan, once.
    [[nodiscard]] std::optional<PluginScanResult> take_result();

private:
    struct State;

    void join();

    std::shared_ptr<State> state_;
    std::thread thread_; // last: starts when everything above exists
};

} // namespace evenflow::app
