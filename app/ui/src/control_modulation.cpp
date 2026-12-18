// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/control_modulation.hpp>

namespace evenflow::app {

ControlModulation control_modulation(const engine::Project& project, engine::Engine& engine,
                                     const engine::ModulationDestination& destination)
{
    const engine::DestinationAmounts amounts = project.amounts_to(destination);
    return {.modulated = amounts.offsets,
            .driven = amounts.range,
            .now = amounts.any() ? engine.modulated(destination) : std::nullopt};
}

std::string refusal_while_driven(const engine::Project& project,
                                 const engine::ModulationDestination& destination)
{
    return project.amounts_to(destination).range ? driven_refusal : std::string();
}

} // namespace evenflow::app
