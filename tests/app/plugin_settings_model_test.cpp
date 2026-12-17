// SPDX-License-Identifier: AGPL-3.0-or-later

// The plugins page's logic (PLG-1, PLG-2, PLG-3, UI-10): folders, rescans and
// disabled plugins, against real scans of folders of the tests' own and the
// repo's test plugins. Never the machine's own plugin or settings folders.

#include "plugin_test_support.hpp"

#include <evenflow/app/plugin_settings_model.hpp>
#include <evenflow/engine/engine.hpp>

#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace evenflow::app;
using evenflow::engine::Engine;
using evenflow::engine::SandboxMode;
using evenflow::engine::ScanCache;
using evenflow::engine::ScanFolder;
using evenflow::test::PluginFolder;
using evenflow::test::TempFolder;
using evenflow::test::wait_until;
using evenflow::test_plugins::clear_environment;
using evenflow::test_plugins::set_environment;
namespace fs = std::filesystem;

namespace {

constexpr const char* scan_behaviour_env = "EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR";

struct ScanBehaviour {
    explicit ScanBehaviour(const char* value) { set_environment(scan_behaviour_env, value); }
    ~ScanBehaviour() { clear_environment(scan_behaviour_env); }
    ScanBehaviour(const ScanBehaviour&) = delete;
    ScanBehaviour& operator=(const ScanBehaviour&) = delete;
};

std::string text_of(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// The app's side of the page: a manager over the standard folders the test
// names, and a model over it, saved in a settings folder of the test's own.
// `restart()` makes new ones from what was saved, as the next run of the app.
struct Rig {
    TempFolder settings;
    PluginFolder system;  // a standard folder
    PluginFolder own;     // a folder the user adds
    Engine engine;
    std::unique_ptr<PluginManager> manager;
    std::unique_ptr<PluginSettingsModel> model;

    Rig()
    {
        system.add("recorder-instrument");
        own.add("recorder-effect");
    }

    fs::path settings_file() const { return plugin_settings_file(settings.path()); }
    fs::path cache_file() const { return plugin_scan_cache_file(settings.path()); }

    // Opens the app: reads the saved choices, starts the first scan and waits
    // for it unless told not to.
    void restart(bool wait = true)
    {
        model.reset();
        manager.reset();
        std::string trouble;
        PluginSettings saved = load_plugin_settings(settings_file(), &trouble).value_or(PluginSettings{});
        const std::vector<ScanFolder> standard = system.folders();
        manager = std::make_unique<PluginManager>(
            engine.plugins(),
            PluginManagerSetup{.programs = evenflow::test::real_programs(),
                               .folders = saved.folders(standard),
                               .cache_file = cache_file(),
                               .scan_timeout = std::chrono::seconds(60)});
        model = std::make_unique<PluginSettingsModel>(
            *manager, PluginSettingsModel::Setup{.standard = standard,
                                                 .settings = saved,
                                                 .settings_file = settings_file(),
                                                 .cache_file = cache_file(),
                                                 .load_trouble = trouble});
        manager->start();
        if (wait) {
            land();
        }
    }

    // Waits for the running scan to land, as the app's timer does.
    void land()
    {
        REQUIRE(wait_until([&] { return manager->poll(); }));
        model->scan_landed();
    }

    std::set<std::string> found() const
    {
        std::set<std::string> ids;
        for (const auto& plugin : manager->catalog().plugins()) {
            ids.insert(plugin.id);
        }
        return ids;
    }
};

// Adds the folder with the plugin that crashes its scan and scans it twice with
// the crash on, which disables it (PLG-2). The first crash is not enough.
void disable_crashing_plugin(Rig& rig)
{
    const ScanBehaviour crash_when_scanned("crash");
    REQUIRE(rig.model->add_folder(rig.own.path()).empty());
    REQUIRE(rig.model->rescan(false).empty());
    rig.land();
    CHECK(rig.model->disabled().empty());
    REQUIRE(rig.model->rescan(false).empty());
    rig.land();
}

const std::string instrument_id = "org.evenflow.test.recorder-instrument";
const std::string effect_id = "org.evenflow.test.recorder-effect";

} // namespace

TEST_CASE("The page lists the standard folders, then the user's, each with its switch",
          "[app][plugins][PLG-1][UI-10]")
{
    Rig rig;
    rig.restart();
    CHECK(rig.model->add_folder(rig.own.path()).empty());
    const fs::path gone = rig.settings.path() / "not-there";
    CHECK(rig.model->add_folder(gone).empty());

    const auto rows = rig.model->folders();

    REQUIRE(rows.size() == 3);
    CHECK(rows[0].path == rig.system.path());
    CHECK(rows[0].standard);
    CHECK(rows[0].enabled);
    CHECK(rows[0].exists);
    CHECK(rows[1].path == rig.own.path());
    CHECK_FALSE(rows[1].standard);
    CHECK(rows[2].path == gone);
    CHECK_FALSE(rows[2].exists);
}

TEST_CASE("A folder that is switched off is not scanned, and on again it is",
          "[app][plugins][PLG-1][UI-10]")
{
    Rig rig;
    rig.restart();
    REQUIRE(rig.found() == std::set<std::string>{instrument_id});
    CHECK_FALSE(rig.model->needs_rescan());

    CHECK(rig.model->set_folder_enabled(0, false).empty());
    CHECK_FALSE(rig.model->folders()[0].enabled);
    CHECK(rig.model->needs_rescan());
    CHECK(rig.model->rescan(false).empty());
    rig.land();
    CHECK_FALSE(rig.model->needs_rescan());
    CHECK(rig.found().empty());

    CHECK(rig.model->set_folder_enabled(0, true).empty());
    CHECK(rig.model->rescan(false).empty());
    rig.land();
    CHECK(rig.found() == std::set<std::string>{instrument_id});
}

TEST_CASE("A folder the user adds is scanned, and removing it takes its plugins away",
          "[app][plugins][PLG-1][UI-10]")
{
    Rig rig;
    rig.restart();

    CHECK(rig.model->add_folder(rig.own.path()).empty());
    CHECK(rig.model->needs_rescan());
    CHECK(rig.model->rescan(false).empty());
    rig.land();
    CHECK(rig.found() == std::set<std::string>{instrument_id, effect_id});

    CHECK(rig.model->remove_folder(1).empty());
    CHECK(rig.model->folders().size() == 1);
    CHECK(rig.model->rescan(false).empty());
    rig.land();
    CHECK(rig.found() == std::set<std::string>{instrument_id});
}

TEST_CASE("A standard folder cannot be removed, nor a folder added twice, nor a row that is not there",
          "[app][plugins][PLG-1][UI-10]")
{
    Rig rig;
    rig.restart();
    REQUIRE(rig.model->add_folder(rig.own.path()).empty());

    CHECK_FALSE(rig.model->remove_folder(0).empty());
    CHECK_FALSE(rig.model->add_folder(rig.own.path()).empty());
    CHECK_FALSE(rig.model->add_folder(rig.system.path()).empty());
    CHECK_FALSE(rig.model->add_folder({}).empty());
    CHECK_FALSE(rig.model->remove_folder(7).empty());
    CHECK_FALSE(rig.model->set_folder_enabled(7, false).empty());
    CHECK(rig.model->folders().size() == 2);
}

TEST_CASE("Folder choices stay after a restart, and are never in the Project",
          "[app][plugins][PLG-1][UI-10]")
{
    Rig rig;
    rig.restart();
    REQUIRE(rig.model->add_folder(rig.own.path()).empty());
    REQUIRE(rig.model->add_folder(rig.settings.path() / "third").empty());
    REQUIRE(rig.model->set_folder_enabled(0, false).empty());
    REQUIRE(rig.model->set_folder_enabled(1, false).empty());
    const auto before = rig.model->folders();

    rig.restart();

    CHECK(rig.model->load_trouble().empty());
    const auto after = rig.model->folders();
    REQUIRE(after.size() == 3);
    for (std::size_t row = 0; row < after.size(); ++row) {
        CHECK(after[row].path == before[row].path);
        CHECK(after[row].enabled == before[row].enabled);
    }
    CHECK_FALSE(after[0].enabled);
    // The first scan of the new run already used the switches.
    CHECK(rig.found().empty());
    CHECK(fs::exists(rig.settings_file()));
}

TEST_CASE("Old or missing settings load: missing means the defaults, a bad file is said and kept",
          "[app][plugins][PLG-1][UI-10]")
{
    Rig rig;
    rig.restart();
    CHECK_FALSE(fs::exists(rig.settings_file()));
    CHECK(rig.model->load_trouble().empty());
    CHECK(rig.model->folders().size() == 1);

    fs::create_directories(rig.settings.path());
    std::ofstream(rig.settings_file(), std::ios::binary) << "not settings at all";
    rig.restart();
    CHECK_FALSE(rig.model->load_trouble().empty());
    CHECK(rig.model->folders().size() == 1);
    CHECK(rig.model->folders()[0].enabled);
    // The bad file stays until the user changes something.
    CHECK(text_of(rig.settings_file()) == "not settings at all");
    CHECK(rig.model->add_folder(rig.own.path()).empty());
    CHECK(text_of(rig.settings_file()) != "not settings at all");
}

TEST_CASE("An edit that cannot be saved still applies and says so", "[app][plugins][PLG-1][UI-10]")
{
    Rig rig;
    rig.restart();
    // A file where the settings folder should be.
    std::ofstream(rig.settings.path() / "blocked") << "file";
    PluginManager manager(rig.engine.plugins(), {.programs = evenflow::test::real_programs(),
                                       .folders = rig.system.folders(),
                                       .cache_file = rig.cache_file()});
    PluginSettingsModel model(
        manager, {.standard = rig.system.folders(),
                  .settings_file = rig.settings.path() / "blocked" / "plugins.conf",
                  .cache_file = rig.cache_file()});

    const std::string said = model.add_folder(rig.own.path());

    CHECK_FALSE(said.empty());
    CHECK(said.find("save") != std::string::npos);
    CHECK(model.folders().size() == 2);
}

TEST_CASE("A rescan runs in the background and the catalog the pickers use is replaced when it lands",
          "[app][plugins][PLG-3][UI-10]")
{
    Rig rig;
    rig.restart();
    REQUIRE(rig.model->add_folder(rig.own.path()).empty());

    CHECK(rig.model->rescan(false).empty());

    CHECK(rig.model->scanning());
    CHECK(rig.model->scan_status().find("Scanning") != std::string::npos);
    // One at a time, and nothing that needs the cache meanwhile.
    CHECK_FALSE(rig.model->rescan(false).empty());
    CHECK_FALSE(rig.model->rescan(true).empty());
    // The pickers have the old list until the scan lands.
    CHECK(rig.manager->catalog().instruments().size() == 1);
    CHECK(rig.manager->catalog().effects().empty());
    rig.land();
    CHECK_FALSE(rig.model->scanning());
    CHECK(rig.manager->catalog().effects().size() == 1);
    const std::string status = rig.model->scan_status();
    CHECK(status.find("2 plugins") != std::string::npos);
    CHECK(status.find("Scanning") == std::string::npos);
}

TEST_CASE("A clean rescan scans every file again; a plain one uses the cache",
          "[app][plugins][PLG-3][UI-10]")
{
    Rig rig;
    rig.restart();
    REQUIRE(rig.model->add_folder(rig.own.path()).empty());

    REQUIRE(rig.model->rescan(false).empty());
    rig.land();
    CHECK(rig.manager->catalog().last_scan().files_scanned == 1); // the new file only
    CHECK(rig.manager->catalog().last_scan().files_cached == 1);

    REQUIRE(rig.model->rescan(true).empty());
    rig.land();
    CHECK(rig.manager->catalog().last_scan().files_scanned == 2);
    CHECK(rig.manager->catalog().last_scan().files_cached == 0);
    CHECK(rig.found() == std::set<std::string>{instrument_id, effect_id});
}

TEST_CASE("A plugin that crashed the scan twice is listed as disabled, with its file and why",
          "[app][plugins][PLG-2][UI-10]")
{
    Rig rig;
    const fs::path crashing = rig.own.add("crash");
    rig.restart();
    disable_crashing_plugin(rig);

    REQUIRE(rig.model->disabled().size() == 1);
    CHECK(rig.model->disabled()[0].file == crashing);
    CHECK(rig.model->disabled()[0].reason.find("Crashed") != std::string::npos);
    // The other plugins are listed all the same.
    CHECK(rig.found() == std::set<std::string>{instrument_id, effect_id});
}

TEST_CASE("Enabling a disabled plugin lasts, and it is scanned again on the next scan",
          "[app][plugins][PLG-2][UI-10]")
{
    Rig rig;
    const fs::path crashing = rig.own.add("crash");
    rig.restart();
    disable_crashing_plugin(rig);
    REQUIRE(rig.model->disabled().size() == 1);
    // While a scan runs, it holds the cache: nothing is enabled then.
    REQUIRE(rig.model->rescan(false).empty());
    CHECK_FALSE(rig.model->enable(0).empty());
    rig.land();
    REQUIRE(rig.model->disabled().size() == 1);
    CHECK_FALSE(rig.model->needs_rescan());

    CHECK(rig.model->enable(0).empty());

    CHECK(rig.model->disabled().empty());
    CHECK(rig.model->needs_rescan());
    CHECK_FALSE(ScanCache::from_text(text_of(rig.cache_file())).is_disabled(crashing));
    CHECK_FALSE(rig.model->enable(0).empty()); // no such row any more

    // After a restart the plugin is scanned (the plugin does not crash now).
    rig.restart();
    CHECK(rig.model->disabled().empty());
    CHECK(rig.manager->catalog().last_scan().files_scanned == 1);
    CHECK(rig.found().size() == 3);
}

TEST_CASE("A disabled plugin stays listed after a restart until it is enabled",
          "[app][plugins][PLG-2][UI-10]")
{
    Rig rig;
    const fs::path crashing = rig.own.add("crash");
    rig.restart();
    disable_crashing_plugin(rig);

    rig.restart();

    REQUIRE(rig.model->disabled().size() == 1);
    CHECK(rig.model->disabled()[0].file == crashing);
    CHECK(rig.manager->catalog().last_scan().files_scanned == 0);
}

TEST_CASE("A clean rescan tries a disabled plugin again", "[app][plugins][PLG-2][PLG-3][UI-10]")
{
    Rig rig;
    rig.own.add("crash");
    rig.restart();
    disable_crashing_plugin(rig);
    REQUIRE(rig.model->disabled().size() == 1);

    REQUIRE(rig.model->rescan(true).empty());
    rig.land();

    CHECK(rig.model->disabled().empty());
    CHECK(rig.found().size() == 3);
}

TEST_CASE("Without the scanner program a rescan says why it cannot run", "[app][plugins][PLG-2][UI-10]")
{
    Rig rig;
    PluginManager manager(rig.engine.plugins(),
                          {.programs = {.scanner = rig.settings.path() / "no-scanner",
                                        .sandbox = rig.settings.path() / "no-sandbox"},
                           .folders = rig.system.folders(),
                           .cache_file = rig.cache_file()});
    manager.start();
    PluginSettingsModel model(manager, {.standard = rig.system.folders(),
                                        .settings_file = rig.settings_file(),
                                        .cache_file = rig.cache_file()});

    CHECK_FALSE(model.rescan(false).empty());
    CHECK_FALSE(model.scanning());
}

TEST_CASE("The page offers the Sandbox modes, Shared first, and keeps the choice",
          "[app][plugins][PLG-10][UI-10]")
{
    Rig rig;
    rig.restart();
    CHECK(rig.model->sandbox_mode() == SandboxMode::shared);
    CHECK(rig.model->set_sandbox_mode(SandboxMode::each_alone).empty());
    CHECK(rig.model->sandbox_mode() == SandboxMode::each_alone);
    // The same choice again changes nothing and says nothing.
    CHECK(rig.model->set_sandbox_mode(SandboxMode::each_alone).empty());
    // It is in the settings file, and not in a Project.
    CHECK(text_of(rig.settings_file()).find("sandbox_mode\teach_alone") != std::string::npos);

    rig.restart();
    CHECK(rig.model->sandbox_mode() == SandboxMode::each_alone);
    CHECK(rig.model->set_sandbox_mode(SandboxMode::shared).empty());
    rig.restart();
    CHECK(rig.model->sandbox_mode() == SandboxMode::shared);
}

TEST_CASE("The page lists the plugins found with a switch to run each alone, and keeps the choice",
          "[app][plugins][PLG-10][UI-10]")
{
    Rig rig;
    rig.restart();
    REQUIRE(rig.model->add_folder(rig.own.path()).empty());
    REQUIRE(rig.model->rescan(false).empty());
    rig.land();

    auto rows = rig.model->sandbox_rows();
    REQUIRE(rows.size() == 2);
    for (const auto& row : rows) {
        CHECK_FALSE(row.alone);
        CHECK_FALSE(row.name.empty());
    }
    const auto effect = std::ranges::find_if(
        rows, [](const auto& row) { return row.key.id == effect_id; });
    REQUIRE(effect != rows.end());
    const std::size_t at = static_cast<std::size_t>(effect - rows.begin());

    CHECK(rig.model->set_run_alone(at, true).empty());
    CHECK(rig.model->sandbox_rows()[at].alone);
    CHECK(rig.model->sandbox_rows()[1 - at].alone == false);
    CHECK(text_of(rig.settings_file()).find("run_alone\tclap\t" + effect_id) != std::string::npos);
    CHECK_FALSE(rig.model->set_run_alone(99, true).empty());

    // After a restart the choice is still there, for the plugin in its format.
    rig.restart(); // the folder is kept, so the first scan finds both
    rows = rig.model->sandbox_rows();
    REQUIRE(rows.size() == 2);
    for (const auto& row : rows) {
        CHECK(row.alone == (row.key.id == effect_id));
    }
    CHECK(rig.model->set_run_alone(at, false).empty());
    CHECK_FALSE(rig.model->sandbox_rows()[at].alone);
}

TEST_CASE("A plugin set to run alone that a scan no longer finds is still listed, so it can be unset",
          "[app][plugins][PLG-10][UI-10]")
{
    Rig rig;
    rig.restart();
    REQUIRE(rig.model->add_folder(rig.own.path()).empty());
    REQUIRE(rig.model->rescan(false).empty());
    rig.land();
    const auto rows = rig.model->sandbox_rows();
    const auto effect = std::ranges::find_if(
        rows, [](const auto& row) { return row.key.id == effect_id; });
    REQUIRE(effect != rows.end());
    REQUIRE(rig.model->set_run_alone(static_cast<std::size_t>(effect - rows.begin()), true).empty());

    // The folder goes, and its plugin with the next scan.
    REQUIRE(rig.model->remove_folder(1).empty());
    REQUIRE(rig.model->rescan(false).empty());
    rig.land();
    const auto after = rig.model->sandbox_rows();
    const auto kept = std::ranges::find_if(
        after, [](const auto& row) { return row.key.id == effect_id; });
    REQUIRE(kept != after.end());
    CHECK(kept->alone);
    CHECK_FALSE(kept->found);
    CHECK(rig.model->set_run_alone(static_cast<std::size_t>(kept - after.begin()), false).empty());
    CHECK(rig.model->sandbox_rows().size() == 1);
}

TEST_CASE("The page says when a change in the Sandbox settings takes effect",
          "[app][plugins][PLG-10][UI-10]")
{
    Rig rig;
    rig.restart();
    const std::string help = rig.model->sandbox_help();
    // Plugins loaded now stay where they are; the rest follows the new choice.
    CHECK(help.find("loaded from now on") != std::string::npos);
    CHECK(help.find("opened") != std::string::npos);
}
