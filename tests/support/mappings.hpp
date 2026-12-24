// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>

#include <vector>

namespace evenflow::test {

// The Project's Amounts without the cables that start its Modulators, which every one that has
// a gate comes with (TOOL-47).
inline std::vector<engine::ModulationAmount> mappings_of(const engine::Project& project)
{
    std::vector<engine::ModulationAmount> all;
    for (const engine::ModulationAmount& amount : project.amounts()) {
        if (!project.is_gate(amount.destination)) {
            all.push_back(amount);
        }
    }
    return all;
}

} // namespace evenflow::test
