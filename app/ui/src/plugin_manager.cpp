// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_manager.hpp>

#include <algorithm>
#include <string>
#include <utility>

namespace evenflow::app {

namespace {

std::string say_missing(std::string_view program)
{
    return "The program " + std::string(program)
           + " was not found next to the app, so plugins cannot be "
             + (program == scanner_program_name ? "found." : "played.");
}

} // namespace

PluginManager::PluginManager(engine::Engine& engine, PluginManagerSetup setup)
    : engine_(engine), setup_(std::move(setup))
{
}

engine::PluginHosting PluginManager::hosting() const
{
    // With no Sandbox program every plugin is missing (PluginHosting).
    return {.sandbox = sandbox_there_ ? setup_.programs.sandbox : std::filesystem::path{},
            .plugins = catalog_.plugins(),
            .wait = setup_.sandbox_wait,
            .loading = setup_.loading};
}

bool PluginManager::scanner_there() const
{
    return std::ranges::none_of(missing_programs(setup_.programs), [](std::string_view program) {
        return program == scanner_program_name;
    });
}

void PluginManager::begin(bool clean)
{
    service_.start({.folders = setup_.folders,
                    .scanner = setup_.programs.scanner,
                    .cache_file = setup_.cache_file,
                    .timeout = setup_.scan_timeout,
                    .clean = clean});
}

void PluginManager::start()
{
    if (started_) {
        return;
    }
    started_ = true;
    catalog_.begin_scan();
    std::vector<std::string> problems;
    for (const std::string_view program : missing_programs(setup_.programs)) {
        problems.push_back(say_missing(program));
        if (program == sandbox_program_name) {
            sandbox_there_ = false;
        }
    }
    catalog_.set_host_available(sandbox_there_);
    catalog_.set_setup_problems(std::move(problems));
    if (!scanner_there()) {
        // Nothing to scan with: the scan is done, with nothing found.
        catalog_.scan_done({});
        engine_.set_plugin_hosting(hosting());
        return;
    }
    begin(false);
}

bool PluginManager::rescan(std::vector<engine::ScanFolder> folders, bool clean)
{
    if (!started_ || service_.busy() || !scanner_there()) {
        return false;
    }
    setup_.folders = std::move(folders);
    begin(clean);
    return true;
}

bool PluginManager::poll()
{
    std::optional<PluginScanResult> result = service_.take_result();
    if (!result) {
        return false;
    }
    catalog_.scan_done(*result);
    // The engine compiles the Project it holds again with the plugins found,
    // loading what it can of the ones that were missing.
    engine_.set_plugin_hosting(hosting());
    return true;
}

} // namespace evenflow::app
