// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/control_modulation.hpp>

#include <evenflow/engine/destination_kinds.hpp>

#include <algorithm>
#include <cassert>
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

StripsDrivenBy::StripsDrivenBy(const engine::Project& project, engine::Engine& engine)
{
    for (const engine::ModulationAmount& amount : project.amounts()) {
        if (const auto of = key(amount.destination)) {
            driven_[*of].amounts.push_back(&amount);
        }
    }
    for (const engine::AutomationLane& lane : project.lanes()) {
        if (const auto of = key(lane.destination)) {
            driven_[*of].lane = &lane;
        }
    }
    for (const engine::Track& track : project.tracks()) {
        for (const engine::Slot& slot : track.slots) {
            if (slot.empty()) {
                continue;
            }
            for (const engine::ClipAutomation& automation : slot.clip->automation) {
                if (const auto of = key(automation.curve.destination)) {
                    driven_[*of].clip = true;
                }
            }
        }
    }
    for (const engine::DestinationReading& each : engine.destination_readings()) {
        const auto of = key(each.destination);
        const auto found = of ? driven_.find(*of) : driven_.end();
        if (found != driven_.end()) {
            found->second.modulated = each.modulated;
            found->second.base = each.base;
        }
    }
}

std::optional<StripsDrivenBy::Key>
StripsDrivenBy::key(const engine::ModulationDestination& destination)
{
    const std::size_t kind = destination.index();
    if (const auto* const volume = std::get_if<engine::TrackVolumeDestination>(&destination)) {
        return Key{kind, volume->track, {}};
    }
    if (const auto* const pan = std::get_if<engine::TrackPanDestination>(&destination)) {
        return Key{kind, pan->track, {}};
    }
    if (const auto* const mute = std::get_if<engine::TrackMuteDestination>(&destination)) {
        return Key{kind, mute->track, {}};
    }
    if (const auto* const send = std::get_if<engine::SendLevelDestination>(&destination)) {
        return Key{kind, send->track, send->to};
    }
    return std::nullopt;
}

const DrivenBy& StripsDrivenBy::of(const engine::ModulationDestination& destination) const
{
    static const DrivenBy nothing;
    const auto of = key(destination);
    assert(of);
    const auto found = of ? driven_.find(*of) : driven_.end();
    return found != driven_.end() ? found->second : nothing;
}

ControlModulation control_modulation(const engine::Project& project, engine::Engine& engine,
                                     const engine::ModulationDestination& destination)
{
    if (!project.has(destination)) {
        return {};
    }
    DrivenBy by{.amounts = {},
                .lane = project.lane(destination),
                .clip = project.has_clip_automation(destination)};
    for (const engine::ModulationAmount& amount : project.amounts()) {
        if (amount.destination == destination) {
            by.amounts.push_back(&amount);
        }
    }
    if (by.any()) {
        by.modulated = engine.modulated(destination);
        by.base = engine.driven_base(destination);
    }
    return control_modulation(project, engine, destination, by);
}

ControlModulation control_modulation(const engine::Project& project, engine::Engine& engine,
                                     const engine::ModulationDestination& destination,
                                     const DrivenBy& by)
{
    const auto sets = [](const engine::ModulationAmount* amount) {
        return amount->mode == engine::ModulationMode::range;
    };
    const bool driven = std::ranges::any_of(by.amounts, sets);
    const bool modulated = !std::ranges::all_of(by.amounts, sets);
    const engine::HeldControl* const held = engine.controllers().held(destination);
    const std::optional<double> automated =
        !driven && (by.lane != nullptr || by.clip)
            ? held != nullptr ? std::optional(held->value) : by.base
            : std::nullopt;
    const engine::AutomationLane* const lane = by.lane;
    std::optional<double> lane_at;
    if (automated && held != nullptr && lane != nullptr) {
        const auto reach =
            engine::destination_reach(project, {.plugins = &engine.plugins(), .cv_span = {}}, destination);
        if (reach) {
            lane_at = reach->range.setting_at(engine::travel_at(
                lane->points(), reach->range, engine.transport().state().tick));
        }
    }
    if (by.amounts.empty()) {
        return {.held = held != nullptr,
                .base = automated,
                .automated = automated.has_value(),
                .lane = lane != nullptr,
                .lane_at = lane_at,
                .destination = destination};
    }
    ControlModulation shown{.modulated = modulated,
                            .driven = driven,
                            .now = by.modulated,
                            .held = held != nullptr,
                            .base = automated,
                            .automated = automated.has_value(),
                            .lane = lane != nullptr,
                            .lane_at = lane_at,
                            .destination = destination};
    for (const engine::ModulationAmount* const amount : by.amounts) {
        shown.sources.push_back({.source = amount->source,
                                 .kind = source_kind(project, amount->source),
                                 .tag = project.tag_of(amount->source),
                                 .range = amount->mode == engine::ModulationMode::range});
        if (shown.sources.back().range) {
            shown.base = held != nullptr ? std::optional(held->value) : by.base;
            shown.low = amount->minimum;
            shown.high = amount->maximum;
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
