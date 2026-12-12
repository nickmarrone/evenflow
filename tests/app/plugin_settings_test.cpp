// SPDX-License-Identifier: AGPL-3.0-or-later

// The plugin folder choices the user's settings keep (PLG-1): the switches of
// the standard folders and the folders the user added, saved beside the audio
// settings, in folders of the tests' own.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/plugin_settings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace evenflow::app;
using evenflow::engine::PluginFormat;
using evenflow::engine::PluginKey;
using evenflow::engine::SandboxMode;
using evenflow::engine::ScanFolder;
using evenflow::test::TempFolder;
namespace fs = std::filesystem;

namespace {

const std::vector<ScanFolder> standard = {{"/home/u/.clap", true}, {"/usr/lib/clap", true}};

} // namespace

TEST_CASE("With nothing chosen the standard folders are scanned, all on", "[app][plugins][PLG-1]")
{
    const PluginSettings settings;

    CHECK(settings.folders(standard) == standard);
    CHECK(settings.standard_enabled("/usr/lib/clap"));
    CHECK(settings.added().empty());
}

TEST_CASE("A standard folder can be switched off and on again", "[app][plugins][PLG-1]")
{
    PluginSettings settings;

    settings.set_standard_enabled("/usr/lib/clap", false);
    CHECK_FALSE(settings.standard_enabled("/usr/lib/clap"));
    CHECK(settings.standard_enabled("/home/u/.clap"));
    const auto off = settings.folders(standard);
    REQUIRE(off.size() == 2);
    CHECK(off[0].enabled);
    CHECK_FALSE(off[1].enabled);
    CHECK(off[1].path == fs::path("/usr/lib/clap"));

    settings.set_standard_enabled("/usr/lib/clap", true);
    CHECK(settings.folders(standard) == standard);
    // Switched on again is as if never touched.
    CHECK(settings == PluginSettings{});
}

TEST_CASE("Folders the user adds follow the standard ones, and can be switched and removed",
          "[app][plugins][PLG-1]")
{
    PluginSettings settings;

    REQUIRE(settings.add_folder("/opt/plugins", standard));
    REQUIRE(settings.add_folder("/mnt/more", standard));
    REQUIRE(settings.set_added_enabled("/opt/plugins", false));

    const auto all = settings.folders(standard);
    REQUIRE(all.size() == 4);
    CHECK(all[2] == ScanFolder{"/opt/plugins", false});
    CHECK(all[3] == ScanFolder{"/mnt/more", true});

    CHECK(settings.remove_folder("/opt/plugins"));
    CHECK(settings.folders(standard).size() == 3);
    CHECK_FALSE(settings.remove_folder("/opt/plugins"));
    // A standard folder is not removed, only switched off.
    CHECK_FALSE(settings.remove_folder("/usr/lib/clap"));
    CHECK_FALSE(settings.set_added_enabled("/usr/lib/clap", false));
}

TEST_CASE("A folder is added once, however its path is written", "[app][plugins][PLG-1]")
{
    PluginSettings settings;

    CHECK(settings.add_folder("/opt/plugins", standard));
    CHECK_FALSE(settings.add_folder("/opt/plugins/", standard));
    CHECK_FALSE(settings.add_folder("/opt/./plugins", standard));
    CHECK_FALSE(settings.add_folder("/usr/lib/clap/", standard)); // already a standard one
    CHECK_FALSE(settings.add_folder("", standard));
    CHECK_FALSE(settings.add_folder("/opt/bad\nname", standard));
    CHECK(settings.added().size() == 1);
    // Removing finds it by the same rule.
    CHECK(settings.remove_folder("/opt/plugins/"));
}

TEST_CASE("The choices survive a save and a load", "[app][plugins][PLG-1]")
{
    PluginSettings settings;
    settings.set_standard_enabled("/usr/lib/clap", false);
    REQUIRE(settings.add_folder("/opt/my plugins", standard));
    REQUIRE(settings.add_folder("/mnt/tab\tand\\slash", standard));
    REQUIRE(settings.set_added_enabled("/mnt/tab\tand\\slash", false));
    TempFolder folder;
    const fs::path file = plugin_settings_file(folder.path() / "settings");

    std::string error;
    REQUIRE(save_plugin_settings(file, settings, &error));
    CHECK(error.empty());
    const auto loaded = load_plugin_settings(file, &error);

    REQUIRE(loaded);
    CHECK(error.empty());
    CHECK(*loaded == settings);
    CHECK(loaded->folders(standard) == settings.folders(standard));
    CHECK(file.parent_path() == folder.path() / "settings");
    CHECK(file.filename() == "plugins.conf");
}

TEST_CASE("A missing settings file is no error and gives nothing to load", "[app][plugins][PLG-1]")
{
    TempFolder folder;
    std::string error = "left over";

    CHECK_FALSE(load_plugin_settings(folder.path() / "plugins.conf", &error));

    CHECK(error.empty());
}

TEST_CASE("A settings file that is not ours or is damaged is reported, not used",
          "[app][plugins][PLG-1]")
{
    std::string error;

    CHECK_FALSE(plugin_settings_from_text("hello\n", &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(plugin_settings_from_text("", &error));
    CHECK_FALSE(plugin_settings_from_text("evenflow-plugin-settings\t99\n", &error));
    CHECK(error.find("99") != std::string::npos);
    CHECK_FALSE(plugin_settings_from_text("evenflow-plugin-settings\t1\nfolder\tmaybe\t/x\n", &error));
    CHECK_FALSE(plugin_settings_from_text("evenflow-plugin-settings\t1\nfolder\ton\n", &error));

    TempFolder folder;
    const fs::path file = folder.path() / "plugins.conf";
    std::ofstream(file, std::ios::binary) << "garbage";
    CHECK_FALSE(load_plugin_settings(file, &error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("Lines from a newer version are ignored, and so are repeats", "[app][plugins][PLG-1]")
{
    const auto loaded = plugin_settings_from_text(
        "evenflow-plugin-settings\t1\n"
        "sandbox_mode\tshared\n"
        "folder_off\t/usr/lib/clap\n"
        "folder_off\t/usr/lib/clap\n"
        "folder\ton\t/opt/a\n"
        "folder\toff\t/opt/a\n"
        "folder\toff\t/opt/b\r\n");

    REQUIRE(loaded);
    CHECK_FALSE(loaded->standard_enabled("/usr/lib/clap"));
    REQUIRE(loaded->added().size() == 2);
    CHECK(loaded->added()[0] == ScanFolder{"/opt/a", true});
    CHECK(loaded->added()[1] == ScanFolder{"/opt/b", false});
}

TEST_CASE("Saving over a file of ours replaces it and a failed save says why", "[app][plugins][PLG-1]")
{
    TempFolder folder;
    const fs::path file = folder.path() / "plugins.conf";
    PluginSettings first;
    first.set_standard_enabled("/usr/lib/clap", false);
    REQUIRE(save_plugin_settings(file, first));
    REQUIRE(save_plugin_settings(file, PluginSettings{}));
    CHECK(*load_plugin_settings(file) == PluginSettings{});

    // A folder where the file should go cannot be replaced.
    const fs::path blocked = folder.path() / "blocked";
    fs::create_directories(blocked / "inner");
    std::string error;
    CHECK_FALSE(save_plugin_settings(blocked, first, &error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("Plugins share one Sandbox and none runs alone until the user says otherwise",
          "[app][plugins][PLG-10]")
{
    const PluginSettings settings;
    CHECK(settings.sandbox_mode() == SandboxMode::shared);
    CHECK(settings.run_alone().empty());
    CHECK_FALSE(settings.runs_alone({PluginFormat::clap, "org.example.reverb"}));
}

TEST_CASE("The Sandbox mode and the plugins run alone survive a save and a load",
          "[app][plugins][PLG-10]")
{
    PluginSettings settings;
    settings.set_sandbox_mode(SandboxMode::by_vendor);
    settings.set_run_alone({PluginFormat::clap, "org.example.reverb"}, true);
    settings.set_run_alone({PluginFormat::vst3, "ABCDEF0123456789ABCDEF0123456789"}, true);
    settings.set_run_alone({PluginFormat::clap, "tab\tand\\slash"}, true);
    // The CLAP and VST3 builds of a plugin are two plugins; a repeat is one.
    settings.set_run_alone({PluginFormat::clap, "org.example.reverb"}, true);
    CHECK(settings.run_alone().size() == 3);
    CHECK(settings.runs_alone({PluginFormat::clap, "org.example.reverb"}));
    CHECK_FALSE(settings.runs_alone({PluginFormat::vst3, "org.example.reverb"}));
    settings.set_run_alone({PluginFormat::clap, "org.example.reverb"}, false);
    settings.set_run_alone({PluginFormat::clap, "org.example.reverb"}, false);
    CHECK(settings.run_alone().size() == 2);
    settings.set_run_alone({PluginFormat::clap, "org.example.reverb"}, true);

    TempFolder folder;
    const fs::path file = plugin_settings_file(folder.path());
    REQUIRE(save_plugin_settings(file, settings));
    const auto loaded = load_plugin_settings(file);

    REQUIRE(loaded);
    CHECK(*loaded == settings);
    CHECK(loaded->sandbox_mode() == SandboxMode::by_vendor);
    CHECK(loaded->run_alone().size() == 3);
    CHECK(loaded->runs_alone({PluginFormat::clap, "tab\tand\\slash"}));
    CHECK(loaded->runs_alone({PluginFormat::vst3, "ABCDEF0123456789ABCDEF0123456789"}));
}

TEST_CASE("A settings file from before the Sandbox modes reads as Shared with none alone",
          "[app][plugins][PLG-10]")
{
    const auto loaded = plugin_settings_from_text(
        "evenflow-plugin-settings\t1\n"
        "folder_off\t/usr/lib/clap\n"
        "folder\ton\t/opt/a\n");

    REQUIRE(loaded);
    CHECK(loaded->sandbox_mode() == SandboxMode::shared);
    CHECK(loaded->run_alone().empty());
    // The file's version is still 1: a settings file of ours does not change
    // shape, it only has lines more.
    CHECK(to_text(*loaded).starts_with("evenflow-plugin-settings\t1\n"));
    // A default is not written, so an older version reads what a newer wrote.
    CHECK(to_text(*loaded).find("sandbox_mode") == std::string::npos);
}

TEST_CASE("A mode word or a plugin line that is not understood is ignored",
          "[app][plugins][PLG-10]")
{
    const auto loaded = plugin_settings_from_text(
        "evenflow-plugin-settings\t1\n"
        "sandbox_mode\tby_vendor\n"
        "sandbox_mode\tsomething_newer\n"
        "run_alone\tclap\torg.example.a\n"
        "run_alone\tclap\torg.example.a\n"
        "run_alone\tau\torg.example.b\n"
        "run_alone\tclap\n"
        "run_alone\tvst3\t\n");

    REQUIRE(loaded);
    // The mode is the last one that was understood.
    CHECK(loaded->sandbox_mode() == SandboxMode::by_vendor);
    REQUIRE(loaded->run_alone().size() == 1);
    CHECK(loaded->run_alone()[0] == PluginKey{PluginFormat::clap, "org.example.a"});
}
