// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <string_view>
#include <vector>

namespace evenflow::app {

// Where the app finds the two programs plugins run in, and where it keeps what
// a scan found (PLG-2, PLG-3, PLG-11).
//
// The build puts the scanner and the Sandbox next to the app's own executable
// (app/CMakeLists.txt): on Linux and Windows in the folder the app is in, and
// on macOS inside the app bundle, in Contents/MacOS beside the executable. So
// one rule serves all three: the folder of the executable.

inline constexpr std::string_view scanner_program_name = "evenflow-plugin-scanner";
inline constexpr std::string_view sandbox_program_name = "evenflow-sandbox";

// What the platform adds to the name of a program: ".exe" on Windows.
[[nodiscard]] std::string_view native_program_suffix() noexcept;

struct PluginPrograms {
    std::filesystem::path scanner;
    std::filesystem::path sandbox;
};

// The programs beside `executable` (the file of the running app, not its
// folder), with `suffix` added to their names. Does not look at the disk.
[[nodiscard]] PluginPrograms plugin_programs_beside(
    const std::filesystem::path& executable,
    std::string_view suffix = native_program_suffix());

// The names of the programs that are not there, for the status area; empty
// when both are.
[[nodiscard]] std::vector<std::string_view> missing_programs(const PluginPrograms& programs);

// The scan cache (PLG-3), in the app's settings folder with the other
// settings.
[[nodiscard]] std::filesystem::path plugin_scan_cache_file(
    const std::filesystem::path& settings_folder);

} // namespace evenflow::app
