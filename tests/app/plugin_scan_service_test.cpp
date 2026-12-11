// SPDX-License-Identifier: AGPL-3.0-or-later

// The scan the app runs in the background (PLG-1, PLG-2, PLG-3): with the real
// scanner program and the repo's test plugins, in folders of the tests' own.

#include "plugin_test_support.hpp"

#include <evenflow/app/plugin_scan_service.hpp>

#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>

using namespace evenflow::app;
using evenflow::engine::ScanCache;
using evenflow::test::PluginFolder;
using evenflow::test::TempFolder;
using evenflow::test::wait_until;
using evenflow::test_plugins::clear_environment;
using evenflow::test_plugins::set_environment;
namespace fs = std::filesystem;

namespace {

constexpr const char* scan_behaviour_env = "EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR";
constexpr const char* scan_started_env = "EVENFLOW_TEST_PLUGIN_SCAN_STARTED";

struct ScanBehaviour {
    explicit ScanBehaviour(const char* value) { set_environment(scan_behaviour_env, value); }
    ~ScanBehaviour() { clear_environment(scan_behaviour_env); }
};

PluginScanSetup setup_for(const PluginFolder& folder, const TempFolder& settings)
{
    return {.folders = folder.folders(),
            .scanner = EVENFLOW_PLUGIN_SCANNER,
            .cache_file = plugin_scan_cache_file(settings.path()),
            .timeout = std::chrono::seconds(60)};
}

std::set<std::string> ids_of(const PluginScanResult& result)
{
    std::set<std::string> ids;
    for (const auto& plugin : result.report.plugins) {
        ids.insert(plugin.id);
    }
    return ids;
}

std::optional<PluginScanResult> wait_for_result(PluginScanService& service)
{
    std::optional<PluginScanResult> result;
    const bool arrived = wait_until([&] {
        result = service.take_result();
        return result.has_value();
    });
    return arrived ? result : std::nullopt;
}

std::string text_of(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

TEST_CASE("The scan runs in the background and hands the plugins over once", "[app][PLG-1]")
{
    PluginFolder folder;
    folder.add("recorder-instrument");
    folder.add("recorder-effect");
    TempFolder settings;
    PluginScanService service;
    CHECK_FALSE(service.busy());

    service.start(setup_for(folder, settings));
    CHECK(service.busy());
    const auto result = wait_for_result(service);

    REQUIRE(result);
    CHECK(ids_of(*result)
          == std::set<std::string>{"org.evenflow.test.recorder-instrument",
                                   "org.evenflow.test.recorder-effect"});
    CHECK_FALSE(result->cancelled);
    CHECK(result->error.empty());
    // Taken once.
    CHECK_FALSE(service.take_result());
    CHECK_FALSE(service.busy());
}

TEST_CASE("Files that have not changed come from the cache the next time", "[app][PLG-3]")
{
    PluginFolder folder;
    folder.add("recorder-instrument");
    folder.add("recorder-effect");
    TempFolder settings;

    {
        PluginScanService first;
        first.start(setup_for(folder, settings));
        const auto result = wait_for_result(first);
        REQUIRE(result);
        CHECK(result->report.files_scanned == 2);
        CHECK(result->report.files_cached == 0);
    }
    REQUIRE(fs::exists(plugin_scan_cache_file(settings.path())));

    // A second scan, as the next start of the app: with no scanner to run,
    // everything must come from the cache.
    PluginScanService second;
    PluginScanSetup setup = setup_for(folder, settings);
    setup.scanner = settings.path() / "no-such-scanner";
    second.start(setup);
    const auto result = wait_for_result(second);

    REQUIRE(result);
    CHECK(result->report.files_scanned == 0);
    CHECK(result->report.files_cached == 2);
    CHECK(result->report.failures.empty());
    CHECK(ids_of(*result).size() == 2);
}

TEST_CASE("A plugin that crashes the scan does not stop the others being listed",
          "[app][PLG-2]")
{
    PluginFolder folder;
    const fs::path crashing = folder.add("crash");
    folder.add("recorder-instrument");
    folder.add("recorder-effect");
    TempFolder settings;
    const ScanBehaviour crash_when_scanned("crash");
    PluginScanService service;

    service.start(setup_for(folder, settings));
    const auto result = wait_for_result(service);

    REQUIRE(result);
    CHECK(ids_of(*result)
          == std::set<std::string>{"org.evenflow.test.recorder-instrument",
                                   "org.evenflow.test.recorder-effect"});
    REQUIRE(result->report.failures.size() == 1);
    CHECK(result->report.failures[0].file == crashing);
}

TEST_CASE("A plugin that hangs the scan is killed after the timeout and the others are listed",
          "[app][PLG-2][serial]")
{
    PluginFolder folder;
    const fs::path hanging = folder.add("crash");
    folder.add("recorder-instrument");
    TempFolder settings;
    const ScanBehaviour hang_when_scanned("hang");
    PluginScanService service;
    PluginScanSetup setup = setup_for(folder, settings);
    setup.timeout = std::chrono::milliseconds(3000);

    service.start(setup);
    const auto result = wait_for_result(service);

    REQUIRE(result);
    CHECK(ids_of(*result) == std::set<std::string>{"org.evenflow.test.recorder-instrument"});
    REQUIRE(result->report.failures.size() == 1);
    CHECK(result->report.failures[0].file == hanging);
    CHECK(result->report.failures[0].kind == evenflow::engine::ScanFailureKind::timed_out);
}

TEST_CASE("Destroying the service during a scan ends it at once, though a plugin hangs",
          "[app][PLG-2]")
{
    PluginFolder folder;
    const fs::path hanging = folder.add("crash");
    TempFolder settings;
    const fs::path started = settings.path() / "hang-started";
    const ScanBehaviour hang_when_scanned("hang");
    set_environment(scan_started_env, started.string());
    PluginScanSetup setup = setup_for(folder, settings);
    // Ten minutes: only quitting can end the scan in time.
    setup.timeout = std::chrono::minutes(10);

    bool hung = false;
    {
        PluginScanService service;
        service.start(setup);
        // The plugin is hanging in the scanner's process.
        hung = wait_until([&] { return fs::exists(started); });
    } // the app quits here
    clear_environment(scan_started_env);

    REQUIRE(hung);
    // What the scan had is saved, and nothing is held against the plugin.
    const ScanCache cache = ScanCache::from_text(text_of(plugin_scan_cache_file(settings.path())));
    CHECK_FALSE(cache.is_disabled(hanging));
    CHECK(cache.empty());
}

TEST_CASE("The service can be destroyed before it ever started, or after its result was never taken",
          "[app][PLG-2]")
{
    PluginFolder folder;
    folder.add("recorder-instrument");
    TempFolder settings;
    {
        PluginScanService never_started;
    }
    {
        PluginScanService untaken;
        untaken.start(setup_for(folder, settings));
    }
    SUCCEED();
}

TEST_CASE("A scan that cannot start its scanner says so and still lands", "[app][PLG-2]")
{
    PluginFolder folder;
    folder.add("recorder-instrument");
    TempFolder settings;
    PluginScanSetup setup = setup_for(folder, settings);
    setup.scanner = settings.path() / "no-such-scanner";
    PluginScanService service;

    service.start(setup);
    const auto result = wait_for_result(service);

    REQUIRE(result);
    CHECK(result->report.plugins.empty());
    CHECK_FALSE(result->report.failures.empty());
}

TEST_CASE("A cache that cannot be saved is reported, and the plugins still come", "[app][PLG-3]")
{
    PluginFolder folder;
    folder.add("recorder-instrument");
    TempFolder settings;
    // A file where the settings folder should be.
    std::ofstream{settings.path() / "blocked"} << "file";
    PluginScanSetup setup = setup_for(folder, settings);
    setup.cache_file = settings.path() / "blocked" / "plugin-scan.cache";
    PluginScanService service;

    service.start(setup);
    const auto result = wait_for_result(service);

    REQUIRE(result);
    CHECK(ids_of(*result).size() == 1);
    CHECK_FALSE(result->error.empty());
}

TEST_CASE("A clean scan ignores the cache and scans every file again", "[app][PLG-3]")
{
    PluginFolder folder;
    folder.add("recorder-instrument");
    folder.add("recorder-effect");
    TempFolder settings;
    {
        PluginScanService first;
        first.start(setup_for(folder, settings));
        REQUIRE(wait_for_result(first));
    }

    PluginScanService service;
    PluginScanSetup setup = setup_for(folder, settings);
    setup.clean = true;
    service.start(setup);
    const auto result = wait_for_result(service);

    REQUIRE(result);
    CHECK(result->report.files_scanned == 2);
    CHECK(result->report.files_cached == 0);
    CHECK(ids_of(*result).size() == 2);
    // What it found is the cache the next ordinary scan uses.
    PluginScanService next;
    PluginScanSetup after = setup_for(folder, settings);
    after.scanner = settings.path() / "no-such-scanner";
    next.start(after);
    const auto again = wait_for_result(next);
    REQUIRE(again);
    CHECK(again->report.files_cached == 2);
}

TEST_CASE("A clean scan tries a disabled plugin again, and an ordinary one does not",
          "[app][PLG-2][PLG-3]")
{
    PluginFolder folder;
    const fs::path crashing = folder.add("crash");
    TempFolder settings;
    {
        // Two scans that crash disable the file (PLG-2).
        const ScanBehaviour crash_when_scanned("crash");
        for (int run = 0; run < 2; ++run) {
            PluginScanService service;
            service.start(setup_for(folder, settings));
            REQUIRE(wait_for_result(service));
        }
    }

    // Without the crash, an ordinary scan still skips it.
    PluginScanService ordinary;
    ordinary.start(setup_for(folder, settings));
    const auto skipped = wait_for_result(ordinary);
    REQUIRE(skipped);
    REQUIRE(skipped->report.disabled.size() == 1);
    CHECK(skipped->report.disabled[0].file == crashing);
    CHECK(skipped->report.files_scanned == 0);

    PluginScanService clean;
    PluginScanSetup setup = setup_for(folder, settings);
    setup.clean = true;
    clean.start(setup);
    const auto result = wait_for_result(clean);
    REQUIRE(result);
    CHECK(result->report.disabled.empty());
    CHECK(result->report.files_scanned == 1);
}
