// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Where the build puts each test plugin. The CMake helper that places them is
// evenflow_add_test_plugin() in tests/test_plugins/CMakeLists.txt; the layouts
// per platform are
//   CLAP  Linux, Windows  clap/evenflow-test-<slug>.clap            (the shared library)
//         macOS           clap/evenflow-test-<slug>.clap/Contents/MacOS/evenflow-test-<slug>
//   VST3  Linux           vst3/evenflow-test-<slug>.vst3/Contents/<arch>-linux/evenflow-test-<slug>.so
//         Windows         vst3/evenflow-test-<slug>.vst3/Contents/<arch>-win/evenflow-test-<slug>.vst3
//         macOS           vst3/evenflow-test-<slug>.vst3/Contents/MacOS/evenflow-test-<slug>

#include "common/plugin_spec.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace evenflow::test_plugins {

enum class Format { clap, vst3 };

// The bundle (or, for CLAP on Linux and Windows, the file) a host is given.
// `slug` is one of: recorder-instrument, recorder-effect, crash.
std::filesystem::path plugin_bundle(Format format, std::string_view slug);

// The id a host loads plugin `kind` by: its CLAP id, or its VST3 processor
// class id as 32 hexadecimal digits.
std::string plugin_id(Format format, Kind kind);

// The loadable binary inside a CLAP bundle (the bundle itself on Linux and Windows).
std::filesystem::path clap_binary(const std::filesystem::path& bundle);

}  // namespace evenflow::test_plugins
