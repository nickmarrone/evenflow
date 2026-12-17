// SPDX-License-Identifier: AGPL-3.0-or-later

// Finding CLAP and VST3 plugins and caching what was found (PLG-1, PLG-2, PLG-3). The
// plugins scanned are the test plugins (tests/test_plugins); the scanner is the
// real evenflow-plugin-scanner executable, so every scan is a real child process.

#include <evenflow/engine/plugin_scan.hpp>

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <thread>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#ifndef EVENFLOW_PLUGIN_SCANNER
#error "EVENFLOW_PLUGIN_SCANNER must be the path of the scanner executable"
#endif

namespace fs = std::filesystem;
using namespace evenflow::engine;
using evenflow::test_plugins::clear_environment;
using evenflow::test_plugins::Format;
using evenflow::test_plugins::plugin_bundle;
using evenflow::test_plugins::set_environment;

namespace {

constexpr const char* scan_behaviour_env = "EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR";

ScanOptions real_scanner(std::chrono::milliseconds timeout = std::chrono::seconds(30))
{
    return {EVENFLOW_PLUGIN_SCANNER, timeout};
}

// A scanner that cannot run: any scan that needs it fails, so a test that
// still succeeds proved nothing was scanned.
ScanOptions unusable_scanner()
{
    return {fs::temp_directory_path() / "evenflow-no-such-scanner", std::chrono::seconds(30)};
}

// A fresh empty folder, removed with the object.
class TempFolder
{
public:
    TempFolder()
    {
        static std::atomic<int> counter{0};
#ifdef _WIN32
        const int pid = _getpid();
#else
        const int pid = static_cast<int>(::getpid());
#endif
        path_ = fs::temp_directory_path() / ("evenflow-scan-test-" + std::to_string(pid) + "-" +
                                             std::to_string(counter.fetch_add(1)));
        fs::remove_all(path_);
        fs::create_directories(path_);
    }
    ~TempFolder()
    {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;

    const fs::path& path() const { return path_; }

    // Copies a test plugin in (under its own name, or `as`), and returns where it went.
    fs::path add_plugin(std::string_view slug, const fs::path& subfolder = {},
                        std::string_view as = {})
    {
        return add_plugin(Format::clap, slug, subfolder, as);
    }
    fs::path add_plugin(Format format, std::string_view slug, const fs::path& subfolder = {},
                        std::string_view as = {})
    {
        const fs::path source = plugin_bundle(format, slug);
        const fs::path folder = subfolder.empty() ? path_ : path_ / subfolder;
        fs::create_directories(folder);
        const fs::path target = folder / (as.empty() ? source.filename() : fs::path{as});
        fs::copy(source, target, fs::copy_options::recursive);
        return target;
    }

private:
    fs::path path_;
};

// Moves a file's modification time on, as a rebuild or an update would.
void touch(const fs::path& plugin)
{
    // The file that is loaded (inside the bundle on macOS), as a rebuild would change it.
    const fs::path file = clap_module_path(plugin);
    fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds(10));
}

std::set<std::string> ids_of(const ScanReport& report)
{
    std::set<std::string> ids;
    for (const PluginInfo& plugin : report.plugins) {
        ids.insert(plugin.id);
    }
    return ids;
}

const PluginInfo* plugin_with_id(const ScanReport& report, std::string_view id)
{
    for (const PluginInfo& plugin : report.plugins) {
        if (plugin.id == id) {
            return &plugin;
        }
    }
    return nullptr;
}

// Clears the crash-on-scan switch whatever a test does.
struct ScanBehaviour
{
    explicit ScanBehaviour(const char* value) { set_environment(scan_behaviour_env, value); }
    ~ScanBehaviour() { clear_environment(scan_behaviour_env); }
};

const std::set<std::string> test_plugin_ids{"org.evenflow.test.recorder-instrument",
                                            "org.evenflow.test.recorder-effect",
                                            "org.evenflow.test.latent-effect",
                                            "org.evenflow.test.several-outputs",
                                            "org.evenflow.test.sidechain",
                                            "org.evenflow.test.crash"};

// A VST3 class id as the scan gives it: the four words of the id in hex.
std::string vst3_id(evenflow::test_plugins::Kind kind)
{
    return evenflow::test_plugins::plugin_id(evenflow::test_plugins::Format::vst3, kind);
}

}  // namespace

// ---- Where to look (PLG-1) --------------------------------------------------

TEST_CASE("The standard CLAP folders are the platform's, then those in CLAP_PATH",
          "[engine][plugins][PLG-1]")
{
    ScanEnvironment environment;
    environment.home = fs::path{"/home/someone"};
    environment.local_app_data = fs::path{"/appdata"};
    environment.common_program_files = fs::path{"/common"};

#ifdef _WIN32
    constexpr char separator = ';';
#else
    constexpr char separator = ':';
#endif
    environment.clap_path = "/opt/one" + std::string(1, separator) + std::string(1, separator) +
                            "/opt/two" + std::string(1, separator);

    const std::vector<ScanFolder> folders = standard_clap_folders(environment);

    REQUIRE(folders.size() >= 4);
    for (const ScanFolder& folder : folders) {
        CHECK(folder.enabled);
    }
    // CLAP_PATH comes last, in order, without the empty entries.
    CHECK(folders[folders.size() - 2].path == fs::path{"/opt/one"});
    CHECK(folders[folders.size() - 1].path == fs::path{"/opt/two"});
#if defined(__linux__)
    REQUIRE(folders.size() == 4);
    CHECK(folders[0].path == fs::path{"/home/someone/.clap"});
    CHECK(folders[1].path == fs::path{"/usr/lib/clap"});
#endif
}

TEST_CASE("Without a home folder or CLAP_PATH only the system folders remain",
          "[engine][plugins][PLG-1]")
{
    const std::vector<ScanFolder> folders = standard_clap_folders(ScanEnvironment{});
    for (const ScanFolder& folder : folders) {
        CHECK_FALSE(folder.path.empty());
        CHECK(folder.path.is_absolute());
    }
#if defined(__linux__)
    REQUIRE(folders.size() == 1);
    CHECK(folders[0].path == fs::path{"/usr/lib/clap"});
#endif
}

TEST_CASE("The standard VST3 folders are the platform's", "[engine][plugins][PLG-1]")
{
    ScanEnvironment environment;
    environment.home = fs::path{"/home/someone"};
    environment.local_app_data = fs::path{"/appdata"};
    environment.common_program_files = fs::path{"/common"};
    environment.clap_path = "/opt/clap-only";

    const std::vector<ScanFolder> folders = standard_vst3_folders(environment);
    std::vector<fs::path> paths;
    for (const ScanFolder& folder : folders) {
        CHECK(folder.enabled);
        paths.push_back(folder.path);
    }
#if defined(_WIN32)
    CHECK(paths == std::vector<fs::path>{fs::path{"/common"} / "VST3",
                                         fs::path{"/appdata"} / "Programs" / "Common" / "VST3"});
#elif defined(__APPLE__)
    CHECK(paths == std::vector<fs::path>{"/Library/Audio/Plug-Ins/VST3",
                                         "/home/someone/Library/Audio/Plug-Ins/VST3"});
#else
    CHECK(paths == std::vector<fs::path>{"/home/someone/.vst3", "/usr/lib/vst3", "/usr/local/lib/vst3"});
    // Without a home folder only the system folders remain.
    const std::vector<ScanFolder> system = standard_vst3_folders(ScanEnvironment{});
    REQUIRE(system.size() == 2);
    CHECK(system[0].path == fs::path{"/usr/lib/vst3"});
#endif
}

TEST_CASE("The standard plugin folders are the CLAP folders, then the VST3 ones, once each",
          "[engine][plugins][PLG-1]")
{
    ScanEnvironment environment;
    environment.home = fs::path{"/home/someone"};
    environment.local_app_data = fs::path{"/appdata"};
    environment.common_program_files = fs::path{"/common"};
    environment.clap_path = "/opt/clap";

    std::vector<ScanFolder> expected = standard_clap_folders(environment);
    for (const ScanFolder& folder : standard_vst3_folders(environment)) {
        expected.push_back(folder);
    }
    CHECK(standard_plugin_folders(environment) == expected);

#ifndef _WIN32
    // A folder in CLAP_PATH that is also a VST3 folder is listed once.
    environment.clap_path = standard_vst3_folders(environment).front().path.string();
    const std::vector<ScanFolder> folders = standard_plugin_folders(environment);
    CHECK(std::count_if(folders.begin(), folders.end(), [&](const ScanFolder& folder) {
              return folder.path == standard_vst3_folders(environment).front().path;
          }) == 1);
#endif
}

TEST_CASE("Plugin files are found recursively, once each, in enabled folders only",
          "[engine][plugins][PLG-1]")
{
    TempFolder root;
    const fs::path top = root.add_plugin("recorder-effect");
    const fs::path nested = root.add_plugin("recorder-instrument", "vendor/deeper");
    const fs::path in_other = root.add_plugin("crash", "other");
    // Not plugins.
    std::ofstream{root.path() / "readme.txt"} << "hello";
    std::ofstream{root.path() / "vendor" / "library.so"} << "hello";

    SECTION("everything under an enabled folder")
    {
        const std::vector<ScanFolder> folders{{root.path() / "vendor", true}, {top.parent_path() / "other", true}};
        const auto files = find_plugin_files(folders);
        CHECK(std::set<fs::path>(files.begin(), files.end()) == std::set<fs::path>{nested, in_other});
    }
    SECTION("a folder listed twice, or inside another, gives each file once")
    {
        const std::vector<ScanFolder> folders{{root.path(), true}, {root.path(), true},
                                              {root.path() / "vendor", true}};
        const auto files = find_plugin_files(folders);
        CHECK(files.size() == 3);
        CHECK(std::set<fs::path>(files.begin(), files.end()) ==
              std::set<fs::path>{top, nested, in_other});
        CHECK(std::is_sorted(files.begin(), files.end()));
    }
    SECTION("a folder that is switched off is skipped, one that is missing is ignored")
    {
        const std::vector<ScanFolder> folders{{root.path() / "vendor", false},
                                              {root.path() / "other", true},
                                              {root.path() / "does-not-exist", true}};
        CHECK(find_plugin_files(folders) == std::vector<fs::path>{in_other});
    }
}

TEST_CASE("The CLAP test plugins are found and listed", "[engine][plugins][PLG-1]")
{
    // The folder the build puts the test plugins in, where the app would be
    // told to look through a user folder or CLAP_PATH.
    const fs::path folder = plugin_bundle(Format::clap, "crash").parent_path();
    ScanCache cache;

    const std::vector<ScanFolder> folders{{folder, true}};
    const ScanReport report = scan_plugins(folders, cache, real_scanner());

    CHECK(report.failures.empty());
    CHECK(report.files_found == 6);
    CHECK(report.files_scanned == 6);
    CHECK(report.files_cached == 0);
    CHECK(ids_of(report) == test_plugin_ids);
    REQUIRE(report.plugins.size() == 6);

    const PluginInfo* instrument = plugin_with_id(report, "org.evenflow.test.recorder-instrument");
    REQUIRE(instrument != nullptr);
    CHECK(instrument->format == PluginFormat::clap);
    CHECK(instrument->file == plugin_bundle(Format::clap, "recorder-instrument"));
    CHECK(instrument->name == "Evenflow Test Recorder Instrument");
    CHECK(instrument->vendor == "Evenflow");
    CHECK(instrument->version == "1.0.0");
    CHECK_FALSE(instrument->description.empty());
    CHECK(std::count(instrument->features.begin(), instrument->features.end(), "instrument") == 1);
    CHECK(std::count(instrument->features.begin(), instrument->features.end(), "audio-effect") == 0);

    const PluginInfo* effect = plugin_with_id(report, "org.evenflow.test.recorder-effect");
    REQUIRE(effect != nullptr);
    CHECK(std::count(effect->features.begin(), effect->features.end(), "audio-effect") == 1);
    CHECK(std::count(effect->features.begin(), effect->features.end(), "instrument") == 0);

    CHECK(cache.size() == 6);
}

TEST_CASE("VST3 bundles are found beside CLAP files, and nothing inside a bundle is",
          "[engine][plugins][PLG-1]")
{
    TempFolder root;
    const fs::path clap = root.add_plugin(Format::clap, "recorder-effect");
    const fs::path vst3 = root.add_plugin(Format::vst3, "recorder-effect", "vendor");
    // A .clap inside a VST3 bundle is part of the bundle, not a plugin.
    std::ofstream{vst3 / "Contents" / "stray.clap"} << "hello";

    const std::vector<ScanFolder> folders{{root.path(), true}};
    const auto files = find_plugin_files(folders);
    CHECK(std::set<fs::path>(files.begin(), files.end()) == std::set<fs::path>{clap, vst3});
}

TEST_CASE("The VST3 test plugins are found and listed, as instruments and effects",
          "[engine][plugins][PLG-1][PLG-4]")
{
    using evenflow::test_plugins::Kind;
    const fs::path folder = plugin_bundle(Format::vst3, "crash").parent_path();
    ScanCache cache;

    const std::vector<ScanFolder> folders{{folder, true}};
    const ScanReport report = scan_plugins(folders, cache, real_scanner());

    CHECK(report.failures.empty());
    CHECK(report.files_found == 6);
    CHECK(ids_of(report) == std::set<std::string>{vst3_id(Kind::recorder_instrument),
                                                  vst3_id(Kind::recorder_effect),
                                                  vst3_id(Kind::latent_effect),
                                                  vst3_id(Kind::several_outputs),
                                                  vst3_id(Kind::sidechain),
                                                  vst3_id(Kind::crash)});

    const PluginInfo* instrument = plugin_with_id(report, vst3_id(Kind::recorder_instrument));
    REQUIRE(instrument != nullptr);
    CHECK(instrument->format == PluginFormat::vst3);
    CHECK(instrument->file == plugin_bundle(Format::vst3, "recorder-instrument"));
    CHECK(instrument->name == "Evenflow Test Recorder Instrument");
    CHECK(instrument->vendor == "Evenflow");
    CHECK(instrument->version == "1.0.0");
    CHECK(is_instrument(*instrument));
    CHECK_FALSE(is_audio_effect(*instrument));

    const PluginInfo* effect = plugin_with_id(report, vst3_id(Kind::recorder_effect));
    REQUIRE(effect != nullptr);
    CHECK(effect->format == PluginFormat::vst3);
    CHECK(std::count(effect->features.begin(), effect->features.end(), "Fx") == 1);
    CHECK(is_audio_effect(*effect));
    CHECK_FALSE(is_instrument(*effect));
}

TEST_CASE("The CLAP and VST3 builds of a plugin are two plugins, and the cache keeps them apart",
          "[engine][plugins][PLG-1][PLG-3]")
{
    TempFolder folder;
    folder.add_plugin(Format::clap, "recorder-effect");
    folder.add_plugin(Format::vst3, "recorder-effect");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;

    const ScanReport first = scan_plugins(folders, cache, real_scanner());
    CHECK(first.failures.empty());
    REQUIRE(first.plugins.size() == 2);
    std::set<PluginFormat> formats;
    for (const PluginInfo& plugin : first.plugins) {
        formats.insert(plugin.format);
        CHECK(is_audio_effect(plugin));
    }
    CHECK(formats == std::set<PluginFormat>{PluginFormat::clap, PluginFormat::vst3});

    // Read back after a restart, with no scanner to ask.
    ScanCache reloaded = ScanCache::from_text(cache.to_text());
    const ScanReport second = scan_plugins(folders, reloaded, unusable_scanner());
    for (const ScanFailure& failure : second.failures) {
        UNSCOPED_INFO("not answered from the cache: " << failure.file.string());
    }
    CHECK(second.files_cached == 2);
    CHECK(second.plugins == first.plugins);
}

TEST_CASE("A format is named by a word, and only known words name one", "[engine][plugins][PLG-1]")
{
    for (const PluginFormat format : {PluginFormat::clap, PluginFormat::vst3}) {
        CHECK(plugin_format_from_word(plugin_format_word(format)) == format);
    }
    CHECK(plugin_format_word(PluginFormat::clap) == "clap");
    CHECK(plugin_format_word(PluginFormat::vst3) == "vst3");
    CHECK_FALSE(plugin_format_from_word("au").has_value());
    CHECK_FALSE(plugin_format_from_word("").has_value());
}

TEST_CASE("A cache written before formats were recorded still holds its CLAP plugins",
          "[engine][plugins][PLG-3]")
{
    const std::string old_cache = "evenflow-scan-cache 2\n"
                                  "file\t/p/a.clap\t7\t9\n"
                                  "plugin\tcom.a\tA\tVendor\t1\tAn A\tinstrument\n"
                                  "crashed\t/p/b.clap\t1\t2\t1\tcrashed\tboom\n"
                                  "end\n";
    const ScanCache cache = ScanCache::from_text(old_cache);
    const ScanCache::Entry* entry = cache.find("/p/a.clap");
    REQUIRE(entry != nullptr);
    REQUIRE(entry->plugins.size() == 1);
    CHECK(entry->plugins[0].format == PluginFormat::clap);
    CHECK(entry->plugins[0].id == "com.a");
    CHECK(entry->plugins[0].features == std::vector<std::string>{"instrument"});
    CHECK_FALSE(cache.is_disabled("/p/b.clap"));
    CHECK(cache.to_text().starts_with("evenflow-scan-cache 3\n"));
}

TEST_CASE("Folders the user adds are scanned, unless they are switched off",
          "[engine][plugins][PLG-1]")
{
    TempFolder user_folder;
    user_folder.add_plugin("recorder-effect");
    ScanCache cache;

    std::vector<ScanFolder> folders{{user_folder.path(), true}};
    CHECK(ids_of(scan_plugins(folders, cache, real_scanner())) ==
          std::set<std::string>{"org.evenflow.test.recorder-effect"});

    folders[0].enabled = false;
    const ScanReport off = scan_plugins(folders, cache, real_scanner());
    CHECK(off.plugins.empty());
    CHECK(off.files_found == 0);
}

// ---- The cache (PLG-3) ------------------------------------------------------

TEST_CASE("Unchanged plugins are not rescanned", "[engine][plugins][PLG-3]")
{
    TempFolder folder;
    folder.add_plugin("recorder-instrument");
    folder.add_plugin("recorder-effect");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;

    const ScanReport first = scan_plugins(folders, cache, real_scanner());
    REQUIRE(first.plugins.size() == 2);
    CHECK(first.files_scanned == 2);

    // The scanner cannot run now, so only the cache can answer.
    const ScanReport second = scan_plugins(folders, cache, unusable_scanner());
    CHECK(second.failures.empty());
    CHECK(second.files_found == 2);
    CHECK(second.files_scanned == 0);
    CHECK(second.files_cached == 2);
    CHECK(second.plugins == first.plugins);
}

TEST_CASE("Only a file whose modification time changed is scanned again", "[engine][plugins][PLG-3]")
{
    TempFolder folder;
    const fs::path instrument = folder.add_plugin("recorder-instrument");
    folder.add_plugin("recorder-effect");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;
    const ScanReport first = scan_plugins(folders, cache, real_scanner());
    REQUIRE(first.plugins.size() == 2);

    touch(instrument);
    const ScanReport second = scan_plugins(folders, cache, real_scanner());
    CHECK(second.files_scanned == 1);
    CHECK(second.files_cached == 1);
    CHECK(second.plugins == first.plugins);

    // And once rescanned, it is cached again under its new time.
    const ScanReport third = scan_plugins(folders, cache, unusable_scanner());
    CHECK(third.files_scanned == 0);
    CHECK(third.files_cached == 2);
}

TEST_CASE("Plugins added later are scanned and removed ones are forgotten", "[engine][plugins][PLG-3]")
{
    TempFolder folder;
    const fs::path effect = folder.add_plugin("recorder-effect");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;
    REQUIRE(scan_plugins(folders, cache, real_scanner()).plugins.size() == 1);

    folder.add_plugin("recorder-instrument");
    const ScanReport added = scan_plugins(folders, cache, real_scanner());
    CHECK(added.files_scanned == 1);
    CHECK(added.files_cached == 1);
    CHECK(added.plugins.size() == 2);
    CHECK(cache.size() == 2);

    fs::remove_all(effect);
    const ScanReport removed = scan_plugins(folders, cache, unusable_scanner());
    CHECK(removed.files_found == 1);
    CHECK(ids_of(removed) == std::set<std::string>{"org.evenflow.test.recorder-instrument"});
    CHECK(cache.size() == 1);
}

TEST_CASE("A clean rescan, from an emptied cache, scans every file again", "[engine][plugins][PLG-3]")
{
    TempFolder folder;
    folder.add_plugin("recorder-instrument");
    folder.add_plugin("recorder-effect");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;
    REQUIRE(scan_plugins(folders, cache, real_scanner()).files_scanned == 2);

    cache.clear();
    CHECK(cache.empty());
    const ScanReport rescan = scan_plugins(folders, cache, real_scanner());
    CHECK(rescan.files_scanned == 2);
    CHECK(rescan.files_cached == 0);
    CHECK(rescan.plugins.size() == 2);
}

TEST_CASE("The cache is stored as text and read back, so it survives a restart",
          "[engine][plugins][PLG-3]")
{
    TempFolder folder;
    folder.add_plugin("recorder-instrument");
    folder.add_plugin("recorder-effect");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;
    const ScanReport first = scan_plugins(folders, cache, real_scanner());
    REQUIRE(first.plugins.size() == 2);

    ScanCache reloaded = ScanCache::from_text(cache.to_text());
    CHECK(reloaded.size() == 2);
    const ScanReport second = scan_plugins(folders, reloaded, unusable_scanner());
    CHECK(second.files_scanned == 0);
    CHECK(second.plugins == first.plugins);
}

TEST_CASE("Names with tabs, newlines and other awkward characters survive the text form",
          "[engine][plugins][PLG-3]")
{
    PluginInfo awkward;
    awkward.format = PluginFormat::vst3;
    awkward.file = fs::path{"/plugins"} / "odd\tname.vst3";
    awkward.id = "id with spaces\\and\\backslashes";
    awkward.name = "Tabs\there\nand newlines\r\n";
    awkward.vendor = "Vendor \xC3\xA9";  // UTF-8
    awkward.version = "";
    awkward.description = "a\\tb";
    awkward.features = {"one", "two words", ""};

    ScanCache cache;
    cache.store(awkward.file, {FileStamp{-5, 12}, {awkward}});
    const ScanCache reloaded = ScanCache::from_text(cache.to_text());

    const ScanCache::Entry* entry = reloaded.find(awkward.file);
    REQUIRE(entry != nullptr);
    CHECK(entry->stamp == FileStamp{-5, 12});
    REQUIRE(entry->plugins.size() == 1);
    CHECK(entry->plugins[0] == awkward);
}

TEST_CASE("A damaged or foreign cache is read as empty", "[engine][plugins][PLG-3]")
{
    ScanCache cache;
    PluginInfo info;
    info.file = "/x.clap";
    info.id = "x";
    cache.store(info.file, {FileStamp{1, 2}, {info}});
    const std::string good = cache.to_text();
    REQUIRE(ScanCache::from_text(good).size() == 1);

    CHECK(ScanCache::from_text("").empty());
    CHECK(ScanCache::from_text("not a cache\n").empty());
    CHECK(ScanCache::from_text("evenflow-scan-cache 999\nend\n").empty());
    // Cut off in the middle, as by a crash while saving.
    CHECK(ScanCache::from_text(good.substr(0, good.size() / 2)).empty());
    CHECK(ScanCache::from_text(good + "garbage after the end\n").empty());
}

// ---- Failing alone (PLG-2) --------------------------------------------------

TEST_CASE("A plugin that crashes while scanned fails alone", "[engine][plugins][PLG-2]")
{
    TempFolder folder;
    const fs::path crashing = folder.add_plugin("crash");
    folder.add_plugin("recorder-instrument");
    folder.add_plugin("recorder-effect");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;

    ScanReport report;
    {
        const ScanBehaviour crash_when_scanned("crash");
        report = scan_plugins(folders, cache, real_scanner());
    }

    REQUIRE(report.failures.size() == 1);
    CHECK(report.failures[0].file == crashing);
    CHECK(report.failures[0].kind == ScanFailureKind::crashed);
    CHECK_FALSE(report.failures[0].detail.empty());
    // The others were found, and the app is still here to say so.
    CHECK(ids_of(report) ==
          std::set<std::string>{"org.evenflow.test.recorder-instrument",
                                "org.evenflow.test.recorder-effect"});
    CHECK(report.files_scanned == 3);

    // A failed file is not cached, so it is tried again, and found once it behaves.
    CHECK(cache.find(crashing) == nullptr);
    const ScanReport again = scan_plugins(folders, cache, real_scanner());
    CHECK(again.failures.empty());
    CHECK(again.files_scanned == 1);
    CHECK(again.files_cached == 2);
    CHECK(ids_of(again) ==
          std::set<std::string>{"org.evenflow.test.recorder-instrument",
                                "org.evenflow.test.recorder-effect", "org.evenflow.test.crash"});
}

TEST_CASE("A plugin that hangs while scanned is killed after the timeout and fails alone",
          "[engine][plugins][PLG-2][serial]")
{
    // The timeout is short, so the healthy plugin must scan within it: run
    // alone ([serial]), since a loaded machine made it time out too.
    TempFolder folder;
    const fs::path hanging = folder.add_plugin("crash");
    folder.add_plugin("recorder-effect");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;

    const ScanBehaviour hang_when_scanned("hang");
    const auto started = std::chrono::steady_clock::now();
    const ScanReport report =
        scan_plugins(folders, cache, real_scanner(std::chrono::milliseconds(1500)));
    const auto elapsed = std::chrono::steady_clock::now() - started;

    REQUIRE(report.failures.size() == 1);
    CHECK(report.failures[0].file == hanging);
    CHECK(report.failures[0].kind == ScanFailureKind::timed_out);
    CHECK(ids_of(report) == std::set<std::string>{"org.evenflow.test.recorder-effect"});
    CHECK(elapsed < std::chrono::seconds(20));
}

TEST_CASE("A cancelled scan kills the scanner that hangs, and blames no plugin",
          "[engine][plugins][PLG-2]")
{
    TempFolder folder;
    const fs::path hanging = folder.add_plugin("crash");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;
    const fs::path started_marker = folder.path().parent_path() / (folder.path().filename().string() + ".started");
    fs::remove(started_marker);

    const ScanBehaviour hang_when_scanned("hang");
    set_environment("EVENFLOW_TEST_PLUGIN_SCAN_STARTED", started_marker.string());
    std::atomic<bool> cancel{false};
    // A timeout of ten minutes: only the cancel can end the scan in time.
    ScanOptions options = real_scanner(std::chrono::minutes(10));
    options.cancel = &cancel;

    ScanReport report;
    std::thread scan([&] { report = scan_plugins(folders, cache, options); });
    // Wait for the plugin to be hanging inside the scanner process.
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!fs::exists(started_marker) && std::chrono::steady_clock::now() < give_up) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const bool hung = fs::exists(started_marker);
    cancel = true;
    scan.join();
    clear_environment("EVENFLOW_TEST_PLUGIN_SCAN_STARTED");
    std::error_code ignored;
    fs::remove(started_marker, ignored);

    REQUIRE(hung);
    CHECK(report.cancelled);
    CHECK(report.files_scanned == 1);
    // Nothing is held against the plugin: it is no crash, and not disabled.
    CHECK(report.failures.empty());
    CHECK(report.disabled.empty());
    CHECK(report.plugins.empty());
    CHECK_FALSE(cache.is_disabled(hanging));
    CHECK(cache.empty());
}

TEST_CASE("A scan cancelled before it begins runs no scanner", "[engine][plugins][PLG-2]")
{
    TempFolder folder;
    folder.add_plugin("recorder-effect");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;
    const std::atomic<bool> cancel{true};
    ScanOptions options = unusable_scanner();
    options.cancel = &cancel;

    const ScanReport report = scan_plugins(folders, cache, options);

    CHECK(report.cancelled);
    CHECK(report.files_found == 1);
    CHECK(report.files_scanned == 0);
    CHECK(report.failures.empty());
    CHECK(cache.empty());
}

TEST_CASE("A file that is not a plugin fails to load without upsetting the scan",
          "[engine][plugins][PLG-2]")
{
    TempFolder folder;
    const fs::path broken = folder.path() / "broken.clap";
    {
        std::ofstream out{broken, std::ios::binary};
        out << "this is not a shared library";
    }
    folder.add_plugin("recorder-effect");
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;

    const ScanReport report = scan_plugins(folders, cache, real_scanner());

    REQUIRE(report.failures.size() == 1);
    CHECK(report.failures[0].file == broken);
    CHECK(report.failures[0].kind == ScanFailureKind::load_failed);
    CHECK_FALSE(report.failures[0].detail.empty());
    CHECK(ids_of(report) == std::set<std::string>{"org.evenflow.test.recorder-effect"});
}

TEST_CASE("A scanner that cannot be started is a failure per file, not an error",
          "[engine][plugins][PLG-2]")
{
    TempFolder folder;
    folder.add_plugin("recorder-effect");
    folder.add_plugin("recorder-instrument");
    ScanCache cache;

    const std::vector<ScanFolder> folders{{folder.path(), true}};
    const ScanReport report = scan_plugins(folders, cache, unusable_scanner());

    CHECK(report.plugins.empty());
    REQUIRE(report.failures.size() == 2);
    for (const ScanFailure& failure : report.failures) {
        CHECK(failure.kind == ScanFailureKind::scanner_unavailable);
    }
    CHECK(cache.empty());
}

TEST_CASE("A scanner whose answer cannot be read is a failure, not a plugin list",
          "[engine][plugins][PLG-2]")
{
    // A stand-in that exits at once with success but writes no answer.
#ifdef _WIN32
    // Windows has no program that succeeds whatever it is given.
    const fs::path not_a_scanner;
#else
    const fs::path not_a_scanner = fs::exists("/bin/true") ? "/bin/true" : "/usr/bin/true";
#endif
    if (not_a_scanner.empty() || !fs::exists(not_a_scanner)) {
        SKIP("no stand-in executable on this machine");
    }
    TempFolder folder;
    const fs::path file = folder.add_plugin("recorder-effect");

    const FileScan scan = scan_plugin_file(file, {not_a_scanner, std::chrono::seconds(10)});

    REQUIRE(scan.failure.has_value());
    CHECK(scan.failure->kind == ScanFailureKind::bad_output);
    CHECK(scan.plugins.empty());
}

// ---- Disabling a plugin that crashes the scan (PLG-2, PLG-3) ---------------

namespace {

bool lists_file(const std::vector<ScanFailure>& list, const fs::path& file)
{
    return std::any_of(list.begin(), list.end(),
                       [&](const ScanFailure& failure) { return failure.file == file; });
}

// A folder holding the crash test plugin beside one that behaves.
struct CrashFixture
{
    TempFolder folder;
    fs::path crashing = folder.add_plugin("crash");
    fs::path effect = folder.add_plugin("recorder-effect");
    std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;

    // Scans with the crash plugin crashing ("crash"), hanging ("hang") or
    // behaving (nullptr) when it is loaded.
    ScanReport scan(const char* behaviour,
                    std::chrono::milliseconds timeout = std::chrono::seconds(30))
    {
        if (behaviour == nullptr) {
            return scan_plugins(folders, cache, real_scanner(timeout));
        }
        const ScanBehaviour misbehave(behaviour);
        return scan_plugins(folders, cache, real_scanner(timeout));
    }
};

const std::set<std::string> crash_and_effect_ids{"org.evenflow.test.crash",
                                                 "org.evenflow.test.recorder-effect"};

} // namespace

TEST_CASE("The crashing test plugin is disabled after two scans and re-enabled by touching its file",
          "[engine][plugins][test_plugins][TEST-5][PLG-2]")
{
    CrashFixture f;

    const ScanReport first = f.scan("crash");
    CHECK(lists_file(first.failures, f.crashing));
    CHECK(first.disabled.empty());
    CHECK_FALSE(f.cache.is_disabled(f.crashing));

    const ScanReport second = f.scan("crash");
    REQUIRE(lists_file(second.failures, f.crashing));
    CHECK(f.cache.is_disabled(f.crashing));
    REQUIRE(second.disabled.size() == 1);
    CHECK(second.disabled[0].file == f.crashing);
    CHECK(second.disabled[0].kind == ScanFailureKind::crashed);
    CHECK_FALSE(second.disabled[0].detail.empty());

    // Disabled: not scanned again, so it cannot crash again, but still listed.
    const ScanReport third = f.scan("crash");
    CHECK(third.failures.empty());
    CHECK(third.files_found == 2);
    CHECK(third.files_scanned == 0);
    CHECK(third.files_cached == 1);
    REQUIRE(third.disabled.size() == 1);
    CHECK(third.disabled[0].file == f.crashing);
    CHECK(ids_of(third) == std::set<std::string>{"org.evenflow.test.recorder-effect"});

    // A new version of the file is scanned again, and found once it behaves.
    touch(f.crashing);
    const ScanReport after_touch = f.scan(nullptr);
    CHECK(after_touch.failures.empty());
    CHECK(after_touch.disabled.empty());
    CHECK(after_touch.files_scanned == 1);
    CHECK_FALSE(f.cache.is_disabled(f.crashing));
    CHECK(ids_of(after_touch) == crash_and_effect_ids);
}

TEST_CASE("A new version that crashes once is not disabled by the old version's crash",
          "[engine][plugins][test_plugins][TEST-5][PLG-2]")
{
    CrashFixture f;
    f.scan("crash");
    touch(f.crashing);
    const ScanReport report = f.scan("crash");
    CHECK(lists_file(report.failures, f.crashing));
    CHECK(report.disabled.empty());
    CHECK_FALSE(f.cache.is_disabled(f.crashing));
}

TEST_CASE("The user can re-enable a disabled plugin, which gives it two more scans",
          "[engine][plugins][test_plugins][TEST-5][PLG-2]")
{
    CrashFixture f;
    f.scan("crash");
    f.scan("crash");
    REQUIRE(f.cache.is_disabled(f.crashing));
    REQUIRE(f.cache.disabled().size() == 1);
    CHECK(f.cache.disabled()[0].file == f.crashing);

    f.cache.enable(f.crashing);
    CHECK_FALSE(f.cache.is_disabled(f.crashing));
    CHECK(f.cache.disabled().empty());

    // Scanned again; one more crash is not enough to disable it.
    const ScanReport once = f.scan("crash");
    CHECK(once.files_scanned == 1);
    CHECK(lists_file(once.failures, f.crashing));
    CHECK(once.disabled.empty());

    f.scan("crash");
    CHECK(f.cache.is_disabled(f.crashing));

    // Re-enabled while it behaves, it is found.
    f.cache.enable(f.crashing);
    CHECK(ids_of(f.scan(nullptr)) == crash_and_effect_ids);
}

TEST_CASE("A plugin that hangs the scan twice is disabled too",
          "[engine][plugins][test_plugins][TEST-5][PLG-2]")
{
    CrashFixture f;
    // The hanging plugin never answers, so the timeout only sets how long each
    // scan waits; it is long enough that a busy machine still scans the
    // healthy plugin beside it in time.
    constexpr auto timeout = std::chrono::milliseconds(4000);
    f.scan("hang", timeout);
    CHECK_FALSE(f.cache.is_disabled(f.crashing));
    const ScanReport second = f.scan("hang", timeout);
    REQUIRE(second.disabled.size() == 1);
    CHECK(second.disabled[0].kind == ScanFailureKind::timed_out);
    CHECK(f.cache.is_disabled(f.crashing));
}

TEST_CASE("A file that fails to load is tried every time, never disabled",
          "[engine][plugins][PLG-2]")
{
    TempFolder folder;
    const fs::path broken = folder.path() / "broken.clap";
    {
        std::ofstream out{broken, std::ios::binary};
        out << "this is not a shared library";
    }
    const std::vector<ScanFolder> folders{{folder.path(), true}};
    ScanCache cache;

    for (int i = 0; i < 3; ++i) {
        const ScanReport report = scan_plugins(folders, cache, real_scanner());
        CHECK(report.files_scanned == 1);
        CHECK(lists_file(report.failures, broken));
        CHECK(report.disabled.empty());
    }
    CHECK_FALSE(cache.is_disabled(broken));
}

TEST_CASE("A clean rescan scans disabled plugins again",
          "[engine][plugins][test_plugins][TEST-5][PLG-3]")
{
    CrashFixture f;
    f.scan("crash");
    f.scan("crash");
    REQUIRE(f.cache.is_disabled(f.crashing));

    f.cache.clear();
    CHECK_FALSE(f.cache.is_disabled(f.crashing));
    CHECK(f.cache.disabled().empty());
    const ScanReport rescan = f.scan(nullptr);
    CHECK(rescan.files_scanned == 2);
    CHECK(rescan.disabled.empty());
    CHECK(ids_of(rescan) == crash_and_effect_ids);
}

TEST_CASE("Crashes are remembered across a restart, so two app runs disable a plugin",
          "[engine][plugins][test_plugins][TEST-5][PLG-2][PLG-3]")
{
    CrashFixture f;
    f.scan("crash");
    f.cache = ScanCache::from_text(f.cache.to_text());
    CHECK_FALSE(f.cache.is_disabled(f.crashing));
    f.scan("crash");
    REQUIRE(f.cache.is_disabled(f.crashing));

    const ScanCache reloaded = ScanCache::from_text(f.cache.to_text());
    CHECK(reloaded.is_disabled(f.crashing));
    REQUIRE(reloaded.disabled().size() == 1);
    CHECK(reloaded.disabled()[0].file == f.crashing);
    CHECK(reloaded.disabled()[0].kind == ScanFailureKind::crashed);
    CHECK(reloaded.disabled()[0].detail == f.cache.disabled()[0].detail);
}

TEST_CASE("Crash records with awkward text survive the text form",
          "[engine][plugins][PLG-2][PLG-3]")
{
    ScanCache cache;
    const fs::path file = fs::path{"/plugins"} / "odd\tname.clap";
    cache.record_crash(file, FileStamp{-7, 3}, ScanFailureKind::timed_out, "line one\nline\ttwo\\");
    CHECK_FALSE(cache.is_disabled(file));
    cache.record_crash(file, FileStamp{-7, 3}, ScanFailureKind::crashed, "second\ttime");
    REQUIRE(cache.is_disabled(file));

    const ScanCache reloaded = ScanCache::from_text(cache.to_text());
    REQUIRE(reloaded.disabled().size() == 1);
    CHECK(reloaded.disabled()[0].file == file);
    CHECK(reloaded.disabled()[0].kind == ScanFailureKind::crashed);
    CHECK(reloaded.disabled()[0].detail == "second\ttime");
    CHECK(reloaded.to_text() == cache.to_text());
}

TEST_CASE("Crash records of files that are gone are forgotten",
          "[engine][plugins][test_plugins][TEST-5][PLG-2]")
{
    CrashFixture f;
    f.scan("crash");
    f.scan("crash");
    REQUIRE(f.cache.is_disabled(f.crashing));
    fs::remove_all(f.crashing);
    const ScanReport report = f.scan(nullptr);
    CHECK(report.disabled.empty());
    CHECK(f.cache.disabled().empty());
    CHECK_FALSE(f.cache.is_disabled(f.crashing));
}

// ---- What counts as the file changing (PLG-2, PLG-3) -----------------------

TEST_CASE("A bundle's stamp changes when any file in it changes, or the bundle is touched",
          "[engine][plugins][PLG-2][PLG-3]")
{
    // A macOS .clap is a folder; the stamp of any folder is taken the same way,
    // so this runs everywhere.
    TempFolder folder;
    const fs::path bundle = folder.path() / "Thing.clap";
    fs::create_directories(bundle / "Contents" / "MacOS");
    fs::create_directories(bundle / "Contents" / "Frameworks");
    const auto write = [](const fs::path& path, std::string_view text) {
        std::ofstream out{path, std::ios::binary | std::ios::app};
        out << text;
    };
    write(bundle / "Contents" / "MacOS" / "Thing", "code");
    write(bundle / "Contents" / "Frameworks" / "helper.dylib", "more");
    write(bundle / "Contents" / "Info.plist", "plist");

    const std::optional<FileStamp> original = stamp_of(bundle);
    REQUIRE(original.has_value());
    CHECK(stamp_of(bundle) == original);

    SECTION("a library inside is replaced by a newer one")
    {
        const fs::path helper = bundle / "Contents" / "Frameworks" / "helper.dylib";
        fs::last_write_time(helper, fs::last_write_time(helper) + std::chrono::seconds(10));
        CHECK(stamp_of(bundle) != original);
    }
    SECTION("a file inside grows")
    {
        write(bundle / "Contents" / "Info.plist", "!");
        const std::optional<FileStamp> changed = stamp_of(bundle);
        REQUIRE(changed.has_value());
        CHECK(changed->size != original->size);
    }
    SECTION("the bundle itself is touched")
    {
        fs::last_write_time(bundle, fs::last_write_time(bundle) + std::chrono::seconds(10));
        CHECK(stamp_of(bundle) != original);
    }
}

TEST_CASE("A plugin file's stamp follows its modification time and size",
          "[engine][plugins][PLG-3]")
{
    TempFolder folder;
    const fs::path file = folder.path() / "plain.clap";
    {
        std::ofstream out{file, std::ios::binary};
        out << "code";
    }
    const std::optional<FileStamp> original = stamp_of(file);
    REQUIRE(original.has_value());
    CHECK(original->size == 4);

    fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds(10));
    const std::optional<FileStamp> later = stamp_of(file);
    REQUIRE(later.has_value());
    CHECK(later->modified > original->modified);
    CHECK_FALSE(stamp_of(folder.path() / "missing.clap").has_value());
}
