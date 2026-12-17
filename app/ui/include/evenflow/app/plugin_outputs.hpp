// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace evenflow::app {

// What a further output of a plugin is called (PLG-60), `number` as in
// engine::PluginOutput and `names` as of PluginHost::outputs(): as the plugin has it,
// or by its place, counted from 1 with the first output, if the plugin gives it no name
// or is not loaded.
[[nodiscard]] inline std::string output_name(const std::vector<std::string>& names,
                                             std::uint32_t number)
{
    if (number >= 1 && number <= names.size() && !names[number - 1].empty()) {
        return names[number - 1];
    }
    return "Output " + std::to_string(std::size_t{number} + 1);
}

} // namespace evenflow::app
