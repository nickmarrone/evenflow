// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// CLAP plugins in the Sandbox, hosted directly with the CLAP headers.

#include "plugin_instance.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <string>

struct clap_plugin_entry;

namespace evenflow::sandbox {

// Makes CLAP plugin instances. Each CLAP library is loaded and initialised
// once and kept until the process ends: a library may hold threads or exit
// handlers, and unloading saves nothing a Sandbox needs.
class ClapHost {
public:
    // Creates and initialises plugin `id` from the CLAP file `file`, not yet
    // activated. Throws std::runtime_error, saying why.
    std::unique_ptr<PluginInstance> create(const std::filesystem::path& file,
                                           const std::string& id);

private:
    const clap_plugin_entry& entry(const std::filesystem::path& file);

    std::map<std::filesystem::path, const clap_plugin_entry*> loaded_;
};

} // namespace evenflow::sandbox
