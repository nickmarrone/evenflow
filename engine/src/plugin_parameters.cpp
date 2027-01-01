// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/plugin_parameters.hpp>

#include "instrument_notes.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <variant>

namespace evenflow::engine {

bool is_destination(const PluginParameter& parameter) noexcept
{
    return !parameter.hidden && !parameter.read_only && std::isfinite(parameter.min)
           && std::isfinite(parameter.max) && parameter.min < parameter.max;
}

DestinationRange destination_range(const PluginParameter& parameter) noexcept
{
    if (parameter.stepped) {
        const double steps = std::round(parameter.max - parameter.min);
        // More than this is as good as no steps.
        if (steps >= 1.0 && steps < 65536.0) {
            return DestinationRange::stepped(parameter.min, parameter.max,
                                             static_cast<std::size_t>(steps) + 1);
        }
    }
    // The plugin gets a value the user sets at once, so nothing is smoothed here.
    return {.min = parameter.min, .max = parameter.max, .smoothed = false};
}

PluginParameters::PluginParameters(const std::vector<PluginParameter>& parameters)
    : parameters_(parameters.size())
{
    std::vector<const PluginParameter*> sorted;
    sorted.reserve(parameters.size());
    for (const PluginParameter& parameter : parameters) {
        sorted.push_back(&parameter);
    }
    std::ranges::stable_sort(sorted, {}, &PluginParameter::id);
    for (std::size_t n = 0; n < sorted.size(); ++n) {
        parameters_[n].info = *sorted[n];
        parameters_[n].base = sorted[n]->value;
        parameters_[n].value = sorted[n]->value;
        if (sorted[n]->per_note) {
            parameters_[n].of_notes.assign(InstrumentNotes::max_sounding,
                                           std::numeric_limits<double>::quiet_NaN());
        }
    }
}

PluginParameters::Parameter* PluginParameters::parameter(std::uint32_t id) noexcept
{
    const auto found = std::ranges::lower_bound(
        parameters_, id, {}, [](const Parameter& each) { return each.info.id; });
    return found != parameters_.end() && found->info.id == id ? &*found : nullptr;
}

const PluginParameter* PluginParameters::find(std::uint32_t id) const noexcept
{
    const auto found = std::ranges::lower_bound(
        parameters_, id, {}, [](const Parameter& each) { return each.info.id; });
    return found != parameters_.end() && found->info.id == id ? &found->info : nullptr;
}

bool PluginParameters::set(std::uint32_t id, double value) noexcept
{
    Parameter* const found = parameter(id);
    if (found == nullptr) {
        return false;
    }
    found->held = found->held || found->info.ours; // nobody else keeps it
    hand_over(*found, value, Parameter::Change::set);
    return true;
}

void PluginParameters::hand_over(Parameter& parameter, double value,
                                 Parameter::Change change) noexcept
{
    parameter.info.value = value;
    parameter.set_value.store(value, std::memory_order_relaxed);
    parameter.change.store(change, std::memory_order_release);
    any_set_.store(true, std::memory_order_release);
}

bool PluginParameters::follow(const PluginEdit& edit) noexcept
{
    Parameter* const found = parameter(edit.parameter);
    if (found == nullptr) {
        return false;
    }
    if (edit.kind == PluginEdit::Kind::begin || edit.kind == PluginEdit::Kind::end) {
        found->touched = edit.kind == PluginEdit::Kind::begin;
        return true;
    }
    if (!std::isfinite(edit.value) || edit.value == found->info.value) {
        return false;
    }
    const bool on_its_way =
        found->change.load(std::memory_order_acquire) == Parameter::Change::set;
    if ((on_its_way || found->held)
        && (!found->touched || edit.kind == PluginEdit::Kind::reported)) {
        return false;
    }
    hand_over(*found, edit.value, Parameter::Change::followed);
    return true;
}

std::vector<ParameterValue> PluginParameters::held_values() const
{
    std::vector<ParameterValue> values;
    for (const Parameter& each : parameters_) {
        if (each.held
            || each.change.load(std::memory_order_acquire) == Parameter::Change::set) {
            values.push_back({.parameter = each.info.id, .value = each.info.value});
        }
    }
    return values;
}

void PluginParameters::hold(const std::vector<ParameterValue>& values) noexcept
{
    for (const ParameterValue& each : values) {
        if (set(each.parameter, each.value)) {
            parameter(each.parameter)->held = true;
        }
    }
}

std::vector<PluginParameters::Modulated>
PluginParameters::add_destinations(DeviceId device, const std::vector<ModulationAmount>& amounts,
                                   const std::vector<AutomationLane>& lanes,
                                   DestinationValues& values)
{
    const auto moved = [&](const ModulationDestination& destination) {
        const auto* to = std::get_if<PluginParameterDestination>(&destination);
        Parameter* const found =
            to != nullptr && to->device == device ? parameter(to->parameter) : nullptr;
        if (found != nullptr && is_destination(found->info)) {
            found->modulated = true;
            found->held = found->held || !found->info.modulatable;
        }
    };
    for (const ModulationAmount& amount : amounts) {
        moved(amount.destination);
    }
    for (const AutomationLane& lane : lanes) {
        moved(lane.destination);
    }
    std::vector<Modulated> added;
    for (std::size_t n = 0; n < parameters_.size(); ++n) {
        const PluginParameter& info = parameters_[n].info;
        if (parameters_[n].modulated) {
            added.push_back({.parameter = n,
                             .destination = values.add(PluginParameterDestination{device, info.id},
                                                       destination_range(info))});
        }
    }
    return added;
}

void PluginParameters::set_bases(std::span<const Modulated> modulated,
                                 DestinationValues& values) noexcept EVENFLOW_REALTIME
{
    if (any_set_.exchange(false, std::memory_order_acq_rel)) {
        for (Parameter& each : parameters_) {
            const Parameter::Change change =
                each.change.exchange(Parameter::Change::none, std::memory_order_acq_rel);
            if (change == Parameter::Change::none) {
                continue;
            }
            each.base = each.set_value.load(std::memory_order_relaxed);
            each.waiting = change == Parameter::Change::set;
            any_waiting_ = any_waiting_ || each.waiting;
            if (change == Parameter::Change::followed) {
                each.value = each.base;
            }
        }
    }
    for (const Modulated& each : modulated) {
        values.set_base(each.destination, parameters_[each.parameter].base);
    }
}

void PluginParameters::send_values(Sandbox& sandbox, SandboxSlot slot) noexcept EVENFLOW_REALTIME
{
    if (!any_waiting_) {
        return;
    }
    any_waiting_ = false;
    for (Parameter& each : parameters_) {
        if (!each.waiting) {
            continue;
        }
        PluginEvent event;
        event.kind = PluginEvent::Kind::param_value;
        event.id = each.info.id;
        event.value = each.base;
        if (sandbox.add_event(slot, event)) {
            each.value = each.base;
            each.waiting = false;
        } else {
            any_waiting_ = true;
        }
    }
}

void PluginParameters::send_point(Sandbox& sandbox, SandboxSlot slot, Parameter& moved,
                                  const DestinationBlock& block, std::size_t frame,
                                  std::size_t next) noexcept EVENFLOW_REALTIME
{
    PluginEvent event;
    event.offset = static_cast<std::uint32_t>(frame);
    event.id = moved.info.id;
    if (moved.info.modulatable) {
        // From the value the plugin has, so that the two together are where the
        // parameter is to be, even if a value just set did not get through.
        event.kind = PluginEvent::Kind::param_mod;
        event.value = block.modulated ? block.at(frame) - moved.value : 0.0;
        if (event.value != moved.modulation && sandbox.add_event(slot, event)) {
            moved.modulation = event.value;
        }
    } else if (block.modulated) {
        // A VST3 plugin goes from one value to the next in a straight line, so
        // it also hears of the last frame at which the parameter stood still.
        event.kind = PluginEvent::Kind::param_value;
        event.value = block.at(frame);
        if ((event.value != moved.value || block.at(next) != event.value)
            && sandbox.add_event(slot, event)) {
            moved.value = event.value;
        }
    }
}

void PluginParameters::send_to_note(Sandbox& sandbox, SandboxSlot slot, Parameter& moved,
                                    DestinationValues::Index destination,
                                    const InstrumentNotes& notes, std::size_t place,
                                    const DestinationValues& values, std::size_t frame) noexcept
    EVENFLOW_REALTIME
{
    const InstrumentNotes::Sounding& note = notes.sounding()[place];
    double& sent = moved.of_notes[place];
    // Once a note has its own it goes on, also when an edit took away what made it differ.
    if (!values.hears_voices(destination) && std::isnan(sent)) {
        return;
    }
    PluginEvent event;
    event.kind = PluginEvent::Kind::param_mod;
    event.offset = static_cast<std::uint32_t>(frame);
    event.note_id = note.id;
    event.port = 0;
    event.channel = note.channel();
    event.key = note.pitch();
    event.id = moved.info.id;
    event.value = values.voice_at(destination, static_cast<std::uint64_t>(note.from), note.voice,
                                  frame)
                  - moved.value;
    if (event.value != sent && sandbox.add_event(slot, event)) {
        sent = event.value;
    }
}

void PluginParameters::send(Sandbox& sandbox, SandboxSlot slot,
                            std::span<const Modulated> modulated, const DestinationValues& values,
                            std::size_t frames, const InstrumentNotes* notes) noexcept
    EVENFLOW_REALTIME
{
    for (const Modulated& each : modulated) {
        Parameter& moved = parameters_[each.parameter];
        if (!moved.info.modulatable) {
            // The user's value goes only where no modulation sets another, and
            // again once that has ended.
            moved.waiting = !values.at(each.destination).modulated
                            && (moved.waiting || moved.value != moved.base);
            any_waiting_ = any_waiting_ || moved.waiting;
        }
    }
    send_values(sandbox, slot);
    if (send_again_.exchange(false, std::memory_order_acq_rel)) {
        for (Parameter& each : parameters_) {
            // It differs from every other, so it is sent.
            each.modulation = std::numeric_limits<double>::quiet_NaN();
            std::fill(each.of_notes.begin(), each.of_notes.end(),
                      std::numeric_limits<double>::quiet_NaN());
        }
    }
    if (modulated.empty() || frames == 0) {
        return;
    }
    const auto for_notes = [&](std::size_t frame, bool starting) noexcept EVENFLOW_REALTIME {
        if (notes == nullptr) {
            return;
        }
        for (const Modulated& each : modulated) {
            Parameter& moved = parameters_[each.parameter];
            for (std::size_t place = 0; place < moved.of_notes.size(); ++place) {
                const InstrumentNotes::Sounding& note = notes->sounding()[place];
                if (!note.in_use || note.ended) {
                    continue;
                }
                if (starting && note.started) {
                    moved.of_notes[place] = std::numeric_limits<double>::quiet_NaN();
                    send_to_note(sandbox, slot, moved, each.destination, *notes, place, values,
                                 std::min<std::size_t>(note.offset, frames - 1));
                } else if (!starting && (!note.started || note.offset < frame)) {
                    send_to_note(sandbox, slot, moved, each.destination, *notes, place, values,
                                 frame);
                }
            }
        }
    };
    // First what each note starts with, which it must not go without.
    for_notes(0, true);
    std::size_t lines = modulated.size();
    if (notes != nullptr) {
        const auto playing = static_cast<std::size_t>(
            std::count_if(notes->sounding().begin(), notes->sounding().end(),
                          [](const InstrumentNotes::Sounding& note) noexcept {
                              return note.in_use && !note.ended;
                          }));
        for (const Modulated& each : modulated) {
            lines += parameters_[each.parameter].of_notes.empty()
                             || !values.hears_voices(each.destination)
                         ? 0
                         : playing;
        }
    }
    // The next frame after this one at which one of them jumps.
    const auto next_jump = [&](std::size_t frame) noexcept EVENFLOW_REALTIME {
        std::size_t next = frames;
        for (const Modulated& each : modulated) {
            for (const std::size_t jump : values.at(each.destination).jumps) {
                if (jump > frame) {
                    next = std::min(next, jump);
                    break;
                }
            }
        }
        return next;
    };
    std::size_t jumps = 0;
    for (const Modulated& each : modulated) {
        jumps += values.at(each.destination).jumps.size();
    }
    // Fewer points for each, further apart, where there is no room for them all. A jump has
    // two of its own: the last frame before it, and its own.
    std::size_t room = sandbox.event_room(slot) / lines;
    const bool on_jumps = room > 2 * jumps + 2;
    room -= on_jumps ? 2 * jumps : 0;
    std::size_t spacing = point_spacing;
    while (spacing < frames && (frames + spacing - 1) / spacing + 1 > room) {
        spacing *= 2;
    }
    // The last frame too, or a parameter sent as values would stand still from
    // the last point to the next block.
    const std::size_t last = frames - 1;
    for (std::size_t frame = 0;;) {
        std::size_t next = std::min(frame + spacing, last);
        if (const std::size_t jump = on_jumps ? next_jump(frame) : frames; jump <= next) {
            next = jump > frame + 1 ? jump - 1 : jump;
        }
        for (const Modulated& each : modulated) {
            send_point(sandbox, slot, parameters_[each.parameter], values.at(each.destination),
                       frame, next);
        }
        for_notes(frame, false);
        if (frame == last) {
            break;
        }
        frame = next;
    }
}

} // namespace evenflow::engine
