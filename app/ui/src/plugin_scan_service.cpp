// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_scan_service.hpp>

#include <evenflow/engine/durable_file.hpp>

#include <atomic>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>
#include <utility>

namespace evenflow::app {

struct PluginScanService::State {
    std::atomic<bool> cancel{false};
    // Set last, once the result is in place.
    std::atomic<bool> finished{false};
    std::atomic<bool> running{false};
    std::mutex mutex;
    std::optional<PluginScanResult> result;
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

PluginScanService::PluginScanService() : state_(std::make_shared<State>()) {}

PluginScanService::~PluginScanService()
{
    cancel();
    join();
}

void PluginScanService::join()
{
    if (thread_.joinable()) {
        thread_.join();
    }
}

void PluginScanService::start(PluginScanSetup setup)
{
    if (busy()) {
        return;
    }
    join();
    state_->cancel = false;
    state_->finished = false;
    state_->running = true;
    // The thread holds the state itself, so it needs nothing of the service's.
    try {
        thread_ = std::thread([state = state_, setup = std::move(setup)] {
            PluginScanResult result = run_scan(setup, state->cancel);
            {
                const std::lock_guard lock(state->mutex);
                state->result = std::move(result);
            }
            state->finished = true;
        });
    } catch (const std::system_error&) {
        // No thread to be had: reported as any scan that failed is.
        {
            const std::lock_guard lock(state_->mutex);
            state_->result = PluginScanResult{.report = {}, .cancelled = false,
                                              .error = "The plugin scan could not start"};
        }
        state_->finished = true;
    }
}

void PluginScanService::cancel() noexcept
{
    state_->cancel = true;
}

bool PluginScanService::busy() const noexcept
{
    return state_->running;
}

std::optional<PluginScanResult> PluginScanService::take_result()
{
    if (!state_->finished) {
        return std::nullopt;
    }
    std::optional<PluginScanResult> result;
    {
        const std::lock_guard lock(state_->mutex);
        result = std::exchange(state_->result, std::nullopt);
    }
    if (result) {
        join();
        state_->running = false;
    }
    return result;
}

} // namespace evenflow::app
