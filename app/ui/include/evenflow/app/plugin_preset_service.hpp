// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/plugin_presets.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace evenflow::app {

// Finds the presets that plugins keep themselves (BRW-9) on a thread of its own, as
// PluginScanService finds the plugins. UI thread only.
class PluginPresetService {
public:
    PluginPresetService();
    ~PluginPresetService(); // ends the search, and waits for its thread, which is quick then
    PluginPresetService(const PluginPresetService&) = delete;
    PluginPresetService& operator=(const PluginPresetService&) = delete;

    struct Setup {
        std::vector<std::filesystem::path> clap_files; // each is asked, in a process of its own
        std::vector<std::filesystem::path> vst3_folders;
        engine::ScanOptions options;
    };
    struct Result {
        std::vector<engine::PluginPreset> presets; // by plugin and name
        // Those that crashed, or hung, while they were asked. The rest are there all the same.
        std::vector<engine::ScanFailure> failures;
    };
    // Does nothing while busy().
    void start(Setup setup);
    [[nodiscard]] bool busy() const noexcept;
    [[nodiscard]] std::optional<Result> take_result(); // once

private:
    struct Job;
    std::unique_ptr<Job> job_;
};

} // namespace evenflow::app
