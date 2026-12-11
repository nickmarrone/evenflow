// SPDX-License-Identifier: AGPL-3.0-or-later

// Where the app finds the scanner and the Sandbox, and where the scan cache
// lives (PLG-2, PLG-3, PLG-11).

#include "plugin_test_support.hpp"

#include <evenflow/app/plugin_locations.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

using namespace evenflow::app;
namespace fs = std::filesystem;

TEST_CASE("The programs are found beside the app's executable", "[app][PLG-2][PLG-11]")
{
    const PluginPrograms programs =
        plugin_programs_beside(fs::path{"/opt/evenflow/Evenflow"}, "");
    CHECK(programs.scanner == fs::path{"/opt/evenflow/evenflow-plugin-scanner"});
    CHECK(programs.sandbox == fs::path{"/opt/evenflow/evenflow-sandbox"});
}

TEST_CASE("On Windows the programs are .exe files beside the app", "[app][PLG-2][PLG-11]")
{
    const PluginPrograms programs =
        plugin_programs_beside(fs::path{"/Program Files/Evenflow/Evenflow.exe"}, ".exe");
    CHECK(programs.scanner == fs::path{"/Program Files/Evenflow/evenflow-plugin-scanner.exe"});
    CHECK(programs.sandbox == fs::path{"/Program Files/Evenflow/evenflow-sandbox.exe"});
}

TEST_CASE("In a macOS bundle the programs are beside the executable inside it",
          "[app][PLG-2][PLG-11]")
{
    const PluginPrograms programs = plugin_programs_beside(
        fs::path{"/Applications/Evenflow.app/Contents/MacOS/Evenflow"}, "");
    CHECK(programs.scanner
          == fs::path{"/Applications/Evenflow.app/Contents/MacOS/evenflow-plugin-scanner"});
    CHECK(programs.sandbox
          == fs::path{"/Applications/Evenflow.app/Contents/MacOS/evenflow-sandbox"});
}

TEST_CASE("The platform's own suffix is used unless one is given", "[app][PLG-2]")
{
    const PluginPrograms programs = plugin_programs_beside(fs::path{"/x/Evenflow"});
    CHECK(programs.scanner.filename().string()
          == std::string(scanner_program_name) + std::string(native_program_suffix()));
#ifdef _WIN32
    CHECK(native_program_suffix() == ".exe");
#else
    CHECK(native_program_suffix().empty());
#endif
}

TEST_CASE("The scan cache is in the settings folder with the other settings", "[app][PLG-3]")
{
    const fs::path cache = plugin_scan_cache_file(fs::path{"/home/someone/.config/Evenflow"});
    CHECK(cache.parent_path() == fs::path{"/home/someone/.config/Evenflow"});
    CHECK_FALSE(cache.filename().empty());
}

TEST_CASE("A program that is not there is named", "[app][PLG-2][PLG-11]")
{
    evenflow::test::TempFolder folder;
    const PluginPrograms programs = plugin_programs_beside(folder.path() / "Evenflow", "");

    CHECK(missing_programs(programs).size() == 2);

    std::ofstream{programs.sandbox} << "program";
    const auto missing = missing_programs(programs);
    REQUIRE(missing.size() == 1);
    CHECK(missing[0] == scanner_program_name);

    std::ofstream{programs.scanner} << "program";
    CHECK(missing_programs(programs).empty());
}

TEST_CASE("The programs the build made are found where the tests are told they are",
          "[app][PLG-2][PLG-11]")
{
    // The build puts each next to the app (the app's CMake): the same names.
    const PluginPrograms made = evenflow::test::real_programs();
    CHECK(made.scanner.filename().string()
          == std::string(scanner_program_name) + std::string(native_program_suffix()));
    CHECK(made.sandbox.filename().string()
          == std::string(sandbox_program_name) + std::string(native_program_suffix()));
    CHECK(missing_programs(made).empty());
}
