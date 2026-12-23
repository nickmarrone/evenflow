// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/control_modulation.hpp>

#include <algorithm>
#include <variant>

namespace evenflow::app {

look::Source source_kind(const engine::Project& project, const engine::ModulationSource& source)
{
    if (std::holds_alternative<engine::MacroId>(source)) {
        return look::Source::macro;
    }
    const auto* const id = std::get_if<engine::ModulatorId>(&source);
    const engine::Modulator* const modulator =
        id == nullptr ? nullptr : project.find_modulator(*id);
    if (modulator == nullptr) {
        return look::Source::note;
    }
    return modulator->envelope() != nullptr         ? look::Source::envelope
           : modulator->step_sequencer() != nullptr ? look::Source::sequencer
           : modulator->follower() != nullptr       ? look::Source::follower
           : modulator->random() != nullptr         ? look::Source::random
                                                    : look::Source::lfo;
}

ControlModulation control_modulation(const engine::Project& project, engine::Engine& engine,
                                     const engine::ModulationDestination& destination)
{
    const engine::DestinationAmounts amounts = project.amounts_to(destination);
    if (!amounts.any()) {
        return {};
    }
    ControlModulation shown{.modulated = amounts.offsets,
                            .driven = amounts.range,
                            .now = engine.modulated(destination)};
    for (const engine::ModulationAmount& amount : project.amounts()) {
        if (amount.destination == destination) {
            shown.sources.push_back({.source = amount.source,
                                     .kind = source_kind(project, amount.source),
                                     .tag = project.tag_of(amount.source),
                                     .range = amount.mode == engine::ModulationMode::range});
        }
    }
    std::stable_partition(shown.sources.begin(), shown.sources.end(),
                          [](const ControlModulation::From& from) { return from.range; });
    return shown;
}

std::string refusal_while_driven(const engine::Project& project,
                                 const engine::ModulationDestination& destination)
{
    return project.amounts_to(destination).range ? driven_refusal : std::string();
}

} // namespace evenflow::app
