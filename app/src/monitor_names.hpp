// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// How the window names when a track's input is heard (TRK-11, TRK-34).

#include <evenflow/engine/project.hpp>

#include <array>
#include <string_view>
#include <utility>

namespace evenflow::app {

inline constexpr std::array<std::pair<engine::InputMonitor, const char*>, 3> monitors{
    {{engine::InputMonitor::automatic, "Auto"},
     {engine::InputMonitor::on, "On"},
     {engine::InputMonitor::off, "Off"}}};

[[nodiscard]] constexpr const char* name_of(engine::InputMonitor wanted) noexcept
{
    for (const auto& [monitor, name] : monitors) {
        if (monitor == wanted) {
            return name;
        }
    }
    return "";
}

} // namespace evenflow::app
