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
    const engine::HeldControl* const held = engine.held(destination);
    const std::optional<double> automated =
        !amounts.range && project.lane(destination) != nullptr
            ? held != nullptr ? std::optional(held->value) : engine.driven_base(destination)
            : std::nullopt;
    if (!amounts.any()) {
        return {.held = held != nullptr,
                .base = automated,
                .automated = automated.has_value(),
                .destination = project.has(destination) ? std::optional(destination)
                                                        : std::nullopt};
    }
    ControlModulation shown{.modulated = amounts.offsets,
                            .driven = amounts.range,
                            .now = engine.modulated(destination),
                            .held = held != nullptr,
                            .base = automated,
                            .automated = automated.has_value(),
                            .destination = destination};
    for (const engine::ModulationAmount& amount : project.amounts()) {
        if (amount.destination == destination) {
            shown.sources.push_back({.source = amount.source,
                                     .kind = source_kind(project, amount.source),
                                     .tag = project.tag_of(amount.source),
                                     .range = amount.mode == engine::ModulationMode::range});
            if (shown.sources.back().range) {
                shown.base = held != nullptr ? held->value : engine.driven_base(destination);
                shown.low = amount.minimum;
                shown.high = amount.maximum;
            }
        }
    }
    std::stable_partition(shown.sources.begin(), shown.sources.end(),
                          [](const ControlModulation::From& from) { return from.range; });
    return shown;
}

bool take_over(const engine::Project& project, engine::Engine& engine,
               const engine::ModulationDestination& destination, double value)
{
    // A Lane that rests drives nothing: moving the control is an edit then (AUT-9).
    const bool drives = project.amounts_to(destination).range
                        || (project.lane(destination) != nullptr
                            && (engine.held(destination) != nullptr
                                || engine.driven_base(destination).has_value()));
    if (drives) {
        engine.take_over(destination, value);
    }
    return drives;
}

} // namespace evenflow::app
