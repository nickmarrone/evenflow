// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_scan_service.hpp>

#include "background_job.hpp"

#include <evenflow/engine/durable_file.hpp>

#include <atomic>
#include <exception>
#include <fstream>
#include <iterator>
#include <memory>
#include <utility>

namespace evenflow::app {

struct PluginScanService::Job {
    BackgroundJob<PluginScanResult> job;
};

namespace {

std::string read_text(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// The whole of the thread's work. Never throws.
PluginScanResult run_scan(const PluginScanSetup& setup, const std::atomic<bool>& cancel) noexcept
{
    PluginScanResult result;
    try {
        // A cache that cannot be read costs a rescan, nothing more.
        engine::ScanCache cache = setup.clean
            ? engine::ScanCache{}
            : engine::ScanCache::from_text(read_text(setup.cache_file));
        engine::ScanOptions options;
        options.scanner = setup.scanner;
        options.timeout = setup.timeout;
        options.cancel = &cancel;
        result.report = engine::scan_plugins(setup.folders, cache, options);
        result.cancelled = result.report.cancelled;
        try {
            if (!setup.cache_file.empty()) {
                std::filesystem::create_directories(setup.cache_file.parent_path());
                engine::write_file_durably(setup.cache_file, cache.to_text());
            }
        } catch (const std::exception& problem) {
            result.error = std::string("Could not save the plugin scan cache: ") + problem.what();
        }
    } catch (const std::exception& problem) {
        result.error = std::string("The plugin scan failed: ") + problem.what();
    } catch (...) {
        result.error = "The plugin scan failed";
    }
    return result;
}

} // namespace

PluginScanService::PluginScanService() : job_(std::make_unique<Job>()) {}

PluginScanService::~PluginScanService() = default;

void PluginScanService::start(PluginScanSetup setup)
{
    job_->job.start(
        [setup = std::move(setup)](const std::atomic<bool>& cancel) {
            return run_scan(setup, cancel);
        },
        {.report = {}, .cancelled = false, .error = "The plugin scan could not start"});
}

void PluginScanService::cancel() noexcept
{
    job_->job.cancel();
}

bool PluginScanService::busy() const noexcept
{
    return job_->job.busy();
}

std::optional<PluginScanResult> PluginScanService::take_result()
{
    return job_->job.take();
}

} // namespace evenflow::app
