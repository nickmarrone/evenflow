// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/control_modulation.hpp>

#include <evenflow/engine/destination_kinds.hpp>

#include <algorithm>
#include <type_traits>
#include <variant>

namespace evenflow::app {

look::Source source_kind(const engine::Project& project, const engine::ModulationSource& source)
{
    if (std::holds_alternative<engine::MacroId>(source)) {
        return look::Source::macro;
    }
    const auto* const id = std::get_if<engine::ModuleOutput>(&source);
    const engine::Modulator* const modulator =
        id == nullptr ? nullptr : project.find_modulator(id->module);
    if (modulator == nullptr) {
        return look::Source::note;
    }
    const auto is_one_of = [modulator]<class... Kinds>(std::type_identity<Kinds>...) {
        return (std::holds_alternative<Kinds>(modulator->kind) || ...);
    };
    using std::type_identity;
    // The tools have the colours of what they are nearest to: gates that of steps, shapes that
    // of envelopes, chance that of Random; and what bends a voltage has one of its own.
    if (is_one_of(type_identity<engine::GateSequencer>{}, type_identity<engine::DivMult>{},
                  type_identity<engine::BernoulliGate>{}, type_identity<engine::Logic>{},
                  type_identity<engine::Compare>{})) {
        return look::Source::sequencer;
    }
    if (is_one_of(type_identity<engine::Segments>{}, type_identity<engine::Keyframes>{})) {
        return look::Source::envelope;
    }
    if (is_one_of(type_identity<engine::Noise>{}, type_identity<engine::Hold>{})) {
        return look::Source::random;
    }
    if (is_one_of(type_identity<engine::Attenuverter>{}, type_identity<engine::Vca>{},
                  type_identity<engine::Slew>{}, type_identity<engine::Rectifier>{},
                  type_identity<engine::Quantizer>{})) {
        return look::Source::clip_modulation;
    }
    if (is_one_of(type_identity<engine::NotesToCv>{}, type_identity<engine::HardwareCvIn>{},
                  type_identity<engine::HardwareCvOut>{})) {
        return look::Source::note;
    }
    return modulator->envelope() != nullptr         ? look::Source::envelope
           : modulator->step_sequencer() != nullptr ? look::Source::sequencer
           : modulator->follower() != nullptr       ? look::Source::follower
           : modulator->random() != nullptr         ? look::Source::random
           : modulator->of_clips()                  ? look::Source::clip_modulation
                                                    : look::Source::lfo;
}

namespace {

// By its Lane or by a clip.
bool is_automated(const engine::Project& project, const engine::ModulationDestination& destination)
{
    return project.lane(destination) != nullptr || project.has_clip_automation(destination);
}

} // namespace

ControlModulation control_modulation(const engine::Project& project, engine::Engine& engine,
                                     const engine::ModulationDestination& destination)
{
    const engine::DestinationAmounts amounts = project.amounts_to(destination);
    const engine::HeldControl* const held = engine.controllers().held(destination);
    const std::optional<double> automated =
        !amounts.range && is_automated(project, destination)
            ? held != nullptr ? std::optional(held->value) : engine.driven_base(destination)
            : std::nullopt;
    const engine::AutomationLane* const lane = project.lane(destination);
    std::optional<double> lane_at;
    if (automated && held != nullptr && lane != nullptr) {
        const auto reach =
            engine::destination_reach(project, {.plugins = &engine.plugins(), .cv_span = {}}, destination);
        if (reach) {
            lane_at = reach->range.setting_at(engine::travel_at(
                lane->points(), reach->range, engine.transport().state().tick));
        }
    }
    if (!amounts.any()) {
        return {.held = held != nullptr,
                .base = automated,
                .automated = automated.has_value(),
                .lane = lane != nullptr,
                .lane_at = lane_at,
                .destination = project.has(destination) ? std::optional(destination)
                                                        : std::nullopt};
    }
    ControlModulation shown{.modulated = amounts.offsets,
                            .driven = amounts.range,
                            .now = engine.modulated(destination),
                            .held = held != nullptr,
                            .base = automated,
                            .automated = automated.has_value(),
                            .lane = lane != nullptr,
                            .lane_at = lane_at,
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
    // A Lane that rests drives nothing, nor does a clip that does not play: moving the control
    // is an edit then (AUT-9).
    // While a performance is recorded any is taken over, and its own value stays (REC-4).
    const bool drives = engine.recorder().state().now || project.amounts_to(destination).range
                        || (is_automated(project, destination)
                            && (engine.controllers().held(destination) != nullptr
                                || engine.driven_base(destination).has_value()));
    if (drives) {
        engine.controllers().take_over(destination, value);
    }
    return drives;
}

} // namespace evenflow::app
