// SPDX-License-Identifier: AGPL-3.0-or-later

#include "host/plugin_paths.hpp"

#include <string>

#ifndef EVENFLOW_TEST_PLUGIN_DIR
#error "EVENFLOW_TEST_PLUGIN_DIR must name the directory the test plugins are built into"
#endif

namespace evenflow::test_plugins {

std::filesystem::path plugin_bundle(Format format, std::string_view slug)
{
    const std::string base = "evenflow-test-" + std::string{slug};
    const std::filesystem::path root = EVENFLOW_TEST_PLUGIN_DIR;
    return format == Format::clap ? root / "clap" / (base + ".clap")
                                  : root / "vst3" / (base + ".vst3");
}

std::filesystem::path clap_binary(const std::filesystem::path& bundle)
{
#ifdef __APPLE__
    return bundle / "Contents" / "MacOS" / bundle.stem();
#else
    return bundle;
#endif
}

}  // namespace evenflow::test_plugins
