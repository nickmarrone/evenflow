// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the app's plugin tests share: folders of the repo's test plugins to
// scan (never the machine's own plugin folders), and the real scanner and
// Sandbox programs the build made.

#include "../engine/wav_writer.hpp"
#include "../plugins/playback_support.hpp"

#include <evenflow/app/plugin_manager.hpp>
#include <evenflow/engine/plugin_scan.hpp>

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifndef EVENFLOW_PLUGIN_SCANNER
#error "EVENFLOW_PLUGIN_SCANNER must be the path of the scanner executable"
#endif
#ifndef EVENFLOW_SANDBOX
#error "EVENFLOW_SANDBOX must be the path of the Sandbox executable"
#endif

namespace evenflow::test {

// A new folder that holds copies of test plugins, removed with the object.
class PluginFolder {
public:
    // Copies a test plugin in under its own name, and returns where it went.
    std::filesystem::path add(std::string_view slug)
    {
        const std::filesystem::path source =
            test_plugins::plugin_bundle(test_plugins::Format::clap, slug);
        const std::filesystem::path target = folder_.path() / source.filename();
        std::filesystem::copy(source, target, std::filesystem::copy_options::recursive);
        return target;
    }
    [[nodiscard]] const std::filesystem::path& path() const { return folder_.path(); }
    [[nodiscard]] std::vector<engine::ScanFolder> folders() const { return {{path(), true}}; }

private:
    TempFolder folder_;
};

inline app::PluginPrograms real_programs()
{
    return {.scanner = EVENFLOW_PLUGIN_SCANNER, .sandbox = EVENFLOW_SANDBOX};
}

// Waits for `done` to be true, as long as it takes up to a generous limit,
// and says whether it was. For conditions that come from another thread.
template <class Done>
bool wait_until(Done&& done, std::chrono::seconds limit = std::chrono::seconds(120))
{
    const auto give_up = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= give_up) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

} // namespace evenflow::test
