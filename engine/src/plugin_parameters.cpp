// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/plugin_parameters.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <variant>

namespace evenflow::engine {

namespace {

DestinationRange range_of(const PluginParameter& parameter) noexcept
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

} // namespace

bool is_destination(const PluginParameter& parameter) noexcept
{
    return parameter.modulatable && !parameter.hidden && !parameter.read_only
           && std::isfinite(parameter.min) && std::isfinite(parameter.max)
           && parameter.min < parameter.max;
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
        parameters_[n].value = sorted[n]->value;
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
    found->info.value = value;
    found->set_value.store(value, std::memory_order_relaxed);
    found->set.store(true, std::memory_order_release);
    any_set_.store(true, std::memory_order_release);
    return true;
}

std::vector<PluginParameters::Modulated>
PluginParameters::add_destinations(DeviceId device, const std::vector<ModulationAmount>& amounts,
                                   DestinationValues& values)
{
    for (const ModulationAmount& amount : amounts) {
        const auto* to = std::get_if<PluginParameterDestination>(&amount.destination);
        Parameter* const found =
            to != nullptr && to->device == device ? parameter(to->parameter) : nullptr;
        if (found != nullptr && is_destination(found->info)) {
            found->modulated = true;
        }
    }
    std::vector<Modulated> added;
    for (std::size_t n = 0; n < parameters_.size(); ++n) {
        const PluginParameter& info = parameters_[n].info;
        if (parameters_[n].modulated) {
            added.push_back({.parameter = n,
                             .destination = values.add(PluginParameterDestination{device, info.id},
                                                       range_of(info))});
        }
    }
    return added;
}

void PluginParameters::set_bases(std::span<const Modulated> modulated,
                                 DestinationValues& values) noexcept EVENFLOW_REALTIME
{
    if (any_set_.exchange(false, std::memory_order_acq_rel)) {
        for (Parameter& each : parameters_) {
            if (each.set.exchange(false, std::memory_order_acq_rel)) {
                each.next = each.set_value.load(std::memory_order_relaxed);
                each.waiting = true;
                any_waiting_ = true;
            }
        }
    }
    for (const Modulated& each : modulated) {
        const Parameter& moved = parameters_[each.parameter];
        values.set_base(each.destination, moved.waiting ? moved.next : moved.value);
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
        event.value = each.next;
        if (sandbox.add_event(slot, event)) {
            each.value = each.next;
            each.waiting = false;
        } else {
            any_waiting_ = true;
        }
    }
}

void PluginParameters::send(Sandbox& sandbox, SandboxSlot slot,
                            std::span<const Modulated> modulated, const DestinationValues& values,
                            std::size_t frames) noexcept EVENFLOW_REALTIME
{
    send_values(sandbox, slot);
    if (send_again_.exchange(false, std::memory_order_acq_rel)) {
        for (Parameter& each : parameters_) {
            // It differs from every other, so it is sent.
            each.modulation = std::numeric_limits<double>::quiet_NaN();
        }
    }
    if (modulated.empty()) {
        return;
    }
    // Fewer points for each, further apart, where there is no room for them all.
    const std::size_t room = sandbox.event_room(slot) / modulated.size();
    std::size_t spacing = point_spacing;
    while (spacing < frames && (frames + spacing - 1) / spacing > room) {
        spacing *= 2;
    }
    for (std::size_t frame = 0; frame < frames; frame += spacing) {
        for (const Modulated& each : modulated) {
            Parameter& moved = parameters_[each.parameter];
            // From the value the plugin has, so that the two together are where
            // the parameter is to be, even if a value just set did not get through.
            const DestinationBlock block = values.at(each.destination);
            const double modulation = block.modulated ? block.at(frame) - moved.value : 0.0;
            if (modulation == moved.modulation) {
                continue;
            }
            PluginEvent event;
            event.kind = PluginEvent::Kind::param_mod;
            event.offset = static_cast<std::uint32_t>(frame);
            event.id = moved.info.id;
            event.value = modulation;
            if (sandbox.add_event(slot, event)) {
                moved.modulation = modulation;
            }
        }
    }
}

} // namespace evenflow::engine
