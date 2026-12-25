// SPDX-License-Identifier: AGPL-3.0-or-later

#include "chain.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace evenflow::engine {

namespace {

constexpr double silence = 1.0e-6; // -120 dBFS (FX-5)

bool too_soft(const double* samples, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    return std::all_of(samples, samples + frames, [](double sample) noexcept {
        return std::abs(sample) < silence;
    });
}

} // namespace

StackNode::StackNode() = default;
StackNode::StackNode(StackNode&&) noexcept = default;
StackNode& StackNode::operator=(StackNode&&) noexcept = default;
StackNode::~StackNode() = default;

void Chain::add(const PluginDevice& device, ResolvedPlugin resolved,
                const std::vector<ModulationAmount>& amounts,
                const std::vector<AutomationLane>& lanes, DestinationValues& destinations)
{
    Plugin plugin{.id = device.id,
                  .hosted = std::move(resolved.plugin),
                  .is_instrument = device.role == PluginRole::instrument,
                  .enabled = device.enabled,
                  .loading = resolved.loading,
                  .crashed = resolved.crashed,
                  .latency = resolved.latency};
    if (plugin.hosted != nullptr) {
        plugin.modulated =
            plugin.hosted->parameters().add_destinations(device.id, amounts, lanes, destinations);
        if (plugin.is_instrument) {
            notes_ = std::make_unique<InstrumentNotes>(*plugin.hosted);
        }
    }
    plugin.has_source = device.sidechain.source.has_value();
    if (plugin.has_source || (plugin.hosted != nullptr && plugin.hosted->takes_sidechain())) {
        plugin.side = std::make_unique<SideInput>();
        plugin.side->delay.prepare(plugin.latency);
    }
    entries_.emplace_back(std::move(plugin));
    levels_.push_back(std::make_unique<DeviceLevel>());
}

void Chain::add(const EffectDevice& device, double sample_rate, DestinationValues& destinations,
                const HardwareLink& link)
{
    entries_.emplace_back(std::in_place_type<EffectNode>, device, sample_rate, destinations, link);
    levels_.push_back(std::make_unique<DeviceLevel>());
}

void Chain::send_notes()
{
    notes_ = std::make_unique<InstrumentNotes>(std::get<EffectNode>(entries_.back()).id);
    port_notes_ = std::make_unique<PortNotes>();
}

void Chain::add(StackNode stack)
{
    const std::size_t latest = latency_of(stack, false);
    for (const std::unique_ptr<LayerNode>& layer : stack.layers) {
        layer->align.prepare(latest - layer->chain.running_latency());
    }
    entries_.emplace_back(std::move(stack));
    levels_.push_back(std::make_unique<DeviceLevel>());
}

std::size_t Chain::latency_of(const StackNode& stack, bool running) noexcept
{
    if (running && !stack.enabled) {
        return 0;
    }
    std::size_t latest = 0;
    for (const std::unique_ptr<LayerNode>& layer : stack.layers) {
        latest = std::max(latest, layer->chain.reported_latency());
    }
    return latest;
}

bool Chain::holds(DeviceId device) const noexcept EVENFLOW_REALTIME
{
    return std::ranges::any_of(entries_, [device](const Entry& entry) {
        const auto* const stack = std::get_if<StackNode>(&entry);
        return id_of(entry) == device
               || (stack != nullptr
                   && std::ranges::any_of(stack->layers,
                                          [device](const std::unique_ptr<LayerNode>& layer) {
                                              return layer->chain.holds(device);
                                          }));
    });
}

LayerNode* Chain::layer(LayerId wanted) noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (layer->id == wanted) {
                    return layer.get();
                }
                if (LayerNode* const found = layer->chain.layer(wanted)) {
                    return found;
                }
            }
        }
    }
    return nullptr;
}

Chain::Plugin* Chain::plugin(DeviceId wanted) noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        if (auto* const found = std::get_if<Plugin>(&entry)) {
            if (found->id == wanted) {
                return found;
            }
        } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (Plugin* const in_layer = layer->chain.plugin(wanted)) {
                    return in_layer;
                }
            }
        }
    }
    return nullptr;
}

const Chain::Plugin* Chain::plugin(DeviceId wanted) const noexcept EVENFLOW_REALTIME
{
    // Not changed: the same search finds it.
    return const_cast<Chain*>(this)->plugin(wanted);
}

void Chain::take(PluginOutput output)
{
    if (output.number == 0 || output.number > Sandbox::further_outputs || takes(output)) {
        return;
    }
    if (Plugin* const from = plugin(output.device)) {
        const auto after =
            std::ranges::upper_bound(from->further, output.number, {}, &Further::number);
        from->further.insert(after, Further{.number = output.number, .left = {}, .right = {}});
        from->wanted |= 1u << (output.number - 1);
    }
}

bool Chain::has_instrument() const noexcept
{
    return std::any_of(entries_.begin(), entries_.end(), [](const Entry& entry) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        const auto* const stack = std::get_if<StackNode>(&entry);
        const auto* const effect = std::get_if<EffectNode>(&entry);
        return (plugin != nullptr && plugin->is_instrument)
               || (effect != nullptr && effect->is_instrument())
               || (stack != nullptr && stack->is_instrument);
    });
}

bool Chain::plays_notes() const noexcept EVENFLOW_REALTIME
{
    return notes_ != nullptr
           || std::any_of(entries_.begin(), entries_.end(), [](const Entry& entry) {
                  const auto* const stack = std::get_if<StackNode>(&entry);
                  const auto* const effect = std::get_if<EffectNode>(&entry);
                  return (effect != nullptr && effect->is_instrument())
                         || (stack != nullptr
                             && std::ranges::any_of(stack->layers,
                                                    [](const std::unique_ptr<LayerNode>& layer) {
                                                        return layer->chain.plays_notes();
                                                    }));
              });
}

void Chain::measure_at(double sample_rate) noexcept
{
    meter_slot_frames_ = LevelMeter::slot_frames_for(sample_rate);
    for (Entry& entry : entries_) {
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.measure_at(sample_rate);
            }
        }
    }
}

Chain::DeviceLevel* Chain::level_of(DeviceId device) noexcept EVENFLOW_REALTIME
{
    for (std::size_t place = 0; place < entries_.size(); ++place) {
        if (id_of(entries_[place]) == device) {
            return levels_[place].get();
        }
        if (auto* const stack = std::get_if<StackNode>(&entries_[place])) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (DeviceLevel* const found = layer->chain.level_of(device)) {
                    return found;
                }
            }
        }
    }
    return nullptr;
}

void Chain::measure(std::size_t place) noexcept EVENFLOW_REALTIME
{
    DeviceLevel& level = *levels_[place];
    level.meter.configure(meter_slot_frames_);
    level.meter.add(block_.left, block_.right, block_.frames);
    level.measured = true;
}

void Chain::publish_levels(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    for (const std::unique_ptr<DeviceLevel>& level : levels_) {
        if (!std::exchange(level->measured, false)) {
            level->meter.configure(meter_slot_frames_);
            level->meter.add_silence(frames);
        }
        level->level.publish(level->meter.take());
    }
}

void Chain::reserve_block(std::size_t frames)
{
    for (Entry& entry : entries_) {
        if (auto* const effect = std::get_if<EffectNode>(&entry)) {
            effect->reserve_block(frames);
        } else if (auto* const plugin = std::get_if<Plugin>(&entry)) {
            for (Further& output : plugin->further) {
                output.left.assign(frames, 0.0);
                output.right.assign(frames, 0.0);
            }
            if (plugin->side != nullptr) {
                plugin->side->left.assign(frames, 0.0);
                plugin->side->right.assign(frames, 0.0);
            }
        } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.reserve_block(frames);
                layer->left.assign(frames, 0.0);
                layer->right.assign(frames, 0.0);
                layer->strip.reserve_block(frames);
            }
        }
    }
}

std::size_t Chain::reported_latency() const noexcept
{
    std::size_t frames = 0;
    for (const Entry& entry : entries_) {
        if (const auto* const plugin = std::get_if<Plugin>(&entry)) {
            frames += plugin->latency;
        } else if (const auto* const effect = std::get_if<EffectNode>(&entry)) {
            frames += effect->latency();
        } else {
            frames += latency_of(std::get<StackNode>(entry), false);
        }
    }
    return frames;
}

std::size_t Chain::running_latency() const noexcept
{
    std::size_t frames = 0;
    for (const Entry& entry : entries_) {
        if (const auto* const plugin = std::get_if<Plugin>(&entry)) {
            frames += plugin->runs() ? plugin->latency : 0;
        } else if (const auto* const effect = std::get_if<EffectNode>(&entry)) {
            // An effect of Evenflow's own delays its pass-through while switched
            // off too (TRK-3, FX-7).
            frames += effect->latency();
        } else {
            frames += latency_of(std::get<StackNode>(entry), true);
        }
    }
    return frames;
}

std::size_t Chain::reported_dry_latency() const noexcept
{
    return dry_latency(false);
}

std::size_t Chain::running_dry_latency() const noexcept
{
    return dry_latency(true);
}

std::size_t Chain::dry_latency(bool running) const noexcept
{
    std::size_t frames = 0;
    for (const Entry& entry : entries_) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        const auto* const stack = std::get_if<StackNode>(&entry);
        if (plugin != nullptr && plugin->is_instrument) {
            frames += !running || plugin->runs() ? plugin->latency : 0;
        } else if (const auto* const effect = std::get_if<EffectNode>(&entry);
                   effect != nullptr && effect->is_instrument()) {
            frames += effect->latency();
        } else if (stack != nullptr && stack->is_instrument) {
            frames += latency_of(*stack, running);
        }
    }
    return frames;
}

std::size_t Chain::reported_latency_to(DeviceId device) const noexcept
{
    return latency_to(device, false);
}

std::size_t Chain::running_latency_to(DeviceId device) const noexcept
{
    return latency_to(device, true);
}

std::size_t Chain::running_latency_before(DeviceId device) const noexcept
{
    return latency_to(device, true, false);
}

std::size_t Chain::latency_to(DeviceId device, bool running, bool inclusive) const noexcept
{
    std::size_t frames = 0;
    for (const Entry& entry : entries_) {
        if (const auto* const effect = std::get_if<EffectNode>(&entry)) {
            if (effect->id == device && !inclusive) {
                break;
            }
            frames += effect->latency();
            if (effect->id == device) {
                break;
            }
        } else if (const auto* const plugin = std::get_if<Plugin>(&entry)) {
            if (plugin->id == device && !inclusive) {
                break;
            }
            frames += !running || plugin->runs() ? plugin->latency : 0;
            if (plugin->id == device) {
                break;
            }
        } else {
            const auto& stack = std::get<StackNode>(entry);
            if (stack.id == device && !inclusive) {
                break;
            }
            // Within one of its Layers: up to it there.
            const auto in = std::ranges::find_if(
                stack.layers, [device](const std::unique_ptr<LayerNode>& layer) {
                    return layer->chain.holds(device);
                });
            if (in != stack.layers.end()) {
                return frames + (*in)->chain.latency_to(device, running, inclusive);
            }
            frames += latency_of(stack, running);
            if (stack.id == device) {
                break;
            }
        }
    }
    return frames;
}

void Chain::set_lateness(DestinationValues& destinations, std::size_t late)
{
    for (Entry& entry : entries_) {
        if (const auto* const effect = std::get_if<EffectNode>(&entry)) {
            for (const std::size_t setting : effect->settings) {
                if (setting != EffectNode::no_destination) {
                    destinations.set_lateness(setting, late);
                }
            }
            late += effect->latency();
        } else if (auto* const plugin = std::get_if<Plugin>(&entry)) {
            plugin->lateness = late;
            for (const PluginParameters::Modulated& parameter : plugin->modulated) {
                destinations.set_lateness(parameter.destination, late);
            }
            late += plugin->runs() ? plugin->latency : 0;
        } else {
            const auto& stack = std::get<StackNode>(entry);
            destinations.set_lateness(stack.selector, late);
            // A Layer's strip is where the Layers are lined up.
            const std::size_t lined_up = late + latency_of(stack, false);
            for (const std::unique_ptr<LayerNode>& layer : stack.layers) {
                layer->chain.set_lateness(destinations, late);
                for (const auto setting : {layer->volume, layer->pan, layer->mute}) {
                    destinations.set_lateness(setting, lined_up);
                }
            }
            late += latency_of(stack, true);
        }
    }
}

void Chain::set_use(DestinationValues& destinations, DestinationUse use) const
{
    for (const Entry& entry : entries_) {
        if (const auto* const effect = std::get_if<EffectNode>(&entry)) {
            for (const std::size_t setting : effect->settings) {
                if (setting != EffectNode::no_destination) {
                    destinations.set_use(setting, use);
                }
            }
        } else if (const auto* const plugin = std::get_if<Plugin>(&entry)) {
            for (const PluginParameters::Modulated& parameter : plugin->modulated) {
                destinations.set_use(parameter.destination, use);
            }
        } else {
            const auto& stack = std::get<StackNode>(entry);
            destinations.set_use(stack.selector, use);
            for (const std::unique_ptr<LayerNode>& layer : stack.layers) {
                layer->chain.set_use(destinations, use);
                for (const auto setting : {layer->volume, layer->pan, layer->mute}) {
                    destinations.set_use(setting, use);
                }
            }
        }
    }
}

void Chain::set(const Track& track) noexcept
{
    for (Entry& entry : entries_) {
        if (auto* const effect = std::get_if<EffectNode>(&entry)) {
            if (const auto* const device = track.device<EffectDevice>(effect->id)) {
                effect->set(*device);
            } else if (const auto* const gates = track.device<PitchGateDevice>(effect->id)) {
                effect->set(audio_input_of(*gates));
            }
        } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
            const auto* const as_set = track.device<StackDevice>(stack->id);
            if (as_set != nullptr && stack->selector_value != nullptr) {
                stack->selector_value->store(as_set->selector, std::memory_order_relaxed);
            }
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.set(track);
                if (const Layer* const set = find_layer(track.devices, layer->id)) {
                    layer->gain.store(db_to_gain(set->strip.volume_db), std::memory_order_relaxed);
                    layer->pan_value.store(set->strip.pan, std::memory_order_relaxed);
                    layer->muted.store(set->strip.mute, std::memory_order_relaxed);
                    layer->solo.store(set->strip.solo, std::memory_order_relaxed);
                }
            }
        }
    }
}

const EffectType* Chain::effect_type_of(DeviceId device) const noexcept
{
    // Not changed: the same search finds it.
    const EffectNode* const effect = const_cast<Chain*>(this)->effect_node(device);
    return effect != nullptr ? effect->type : nullptr;
}

std::optional<EffectReading> Chain::take_reading(DeviceId device) noexcept
{
    EffectNode* const effect = effect_node(device);
    return effect != nullptr ? effect->take_reading() : std::nullopt;
}

EffectNode* Chain::effect_node(DeviceId device) noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        auto* const effect = std::get_if<EffectNode>(&entry);
        if (effect != nullptr && effect->id == device) {
            return effect;
        }
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (EffectNode* const found = layer->chain.effect_node(device)) {
                    return found;
                }
            }
        }
    }
    return nullptr;
}

void Chain::listen_to_band(DeviceId device, std::optional<std::size_t> band) noexcept
    EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        if (auto* const effect = std::get_if<EffectNode>(&entry)) {
            effect->playing.effect->listen(effect->id == device ? band : std::nullopt);
        } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.listen_to_band(device, band);
            }
        }
    }
}

std::optional<DeviceId> Chain::take_missing() noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        auto* const plugin = std::get_if<Plugin>(&entry);
        // One that is switched off is told of too: its device shows it.
        if (plugin != nullptr && plugin->hosted == nullptr && !plugin->loading
            && !plugin->crashed && !plugin->reported) {
            plugin->reported = true;
            return plugin->id;
        }
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (const std::optional<DeviceId> found = layer->chain.take_missing()) {
                    return found;
                }
            }
        }
    }
    return std::nullopt;
}

std::optional<DeviceId> Chain::take_broken() noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        if (auto* const effect = std::get_if<EffectNode>(&entry)) {
            if (effect->take_broken()) {
                return effect->id;
            }
        } else if (auto* const plugin = std::get_if<Plugin>(&entry);
                   plugin != nullptr && plugin->hosted != nullptr
                   && plugin->hosted->take_broken()) {
            return plugin->id;
        } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (const std::optional<DeviceId> found = layer->chain.take_broken()) {
                    return found;
                }
            }
        }
    }
    return std::nullopt;
}

void Chain::reset(Entry& entry) noexcept EVENFLOW_REALTIME
{
    if (auto* const effect = std::get_if<EffectNode>(&entry)) {
        effect->reset();
    } else if (auto* const plugin = std::get_if<Plugin>(&entry);
               plugin != nullptr && plugin->hosted != nullptr) {
        plugin->hosted->reset();
        if (plugin->side != nullptr) {
            plugin->side->delay.clear();
        }
    } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
        for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
            layer->chain.reset();
            layer->align.clear();
        }
    }
}

void Chain::reset() noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        reset(entry);
    }
}

void Chain::reset(DeviceId device) noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        if (id_of(entry) == device) {
            reset(entry);
        } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.reset(device);
            }
        }
    }
}

SideInput* Chain::side_of(Entry& entry) noexcept EVENFLOW_REALTIME
{
    if (auto* const plugin = std::get_if<Plugin>(&entry)) {
        return plugin->side.get();
    }
    auto* const effect = std::get_if<EffectNode>(&entry);
    return effect != nullptr ? effect->side.get() : nullptr;
}

DeviceId Chain::id_of(const Entry& entry) noexcept EVENFLOW_REALTIME
{
    return std::visit([](const auto& each) noexcept { return each.id; }, entry);
}

Chain::Side Chain::side(DeviceId device) noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        SideInput* const input = side_of(entry);
        if (input != nullptr && id_of(entry) == device) {
            return {input->left.data(), input->right.data()};
        }
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (const Side found = layer->chain.side(device); found.left != nullptr) {
                    return found;
                }
            }
        }
    }
    return {};
}

void Chain::clear_sides(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        if (SideInput* const input = side_of(entry)) {
            std::fill_n(input->left.data(), frames, 0.0);
            std::fill_n(input->right.data(), frames, 0.0);
        } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.clear_sides(frames);
            }
        }
    }
}

void Chain::send_side(const HostedPlugin& hosted, SideInput& side, bool listened) noexcept
    EVENFLOW_REALTIME
{
    const std::size_t frames = block_.frames;
    if (hosted.takes_sidechain()) {
        const std::array<float*, 2> to = hosted.sandbox().give_sidechain(hosted.slot());
        for (std::size_t n = 0; n < frames; ++n) {
            to[0][n] = static_cast<float>(side.left[n]);
            to[1][n] = static_cast<float>(side.right[n]);
        }
    }
    side.delay.process({side.left.data(), side.right.data()}, frames, block_.fade_frames);
    side.listening.set_target(listened ? 1.0 : 0.0, block_.fade_frames);
    heard_ = side.listening.settled() && !listened ? nullptr : &side;
}

void Chain::set_bases(DestinationValues& destinations) const noexcept EVENFLOW_REALTIME
{
    for (const Entry& entry : entries_) {
        if (const auto* const effect = std::get_if<EffectNode>(&entry)) {
            effect->set_bases(destinations);
        } else if (const auto* const plugin = std::get_if<Plugin>(&entry);
                   plugin != nullptr && plugin->hosted != nullptr) {
            plugin->hosted->parameters().set_bases(plugin->modulated, destinations);
        } else if (const auto* const stack = std::get_if<StackNode>(&entry)) {
            if (stack->selector_value != nullptr) {
                destinations.set_base(stack->selector,
                                      stack->selector_value->load(std::memory_order_relaxed));
            }
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.set_bases(destinations);
                destinations.set_base(layer->volume, layer->gain.load(std::memory_order_relaxed));
                destinations.set_base(layer->pan, layer->pan_value.load(std::memory_order_relaxed));
                destinations.set_base(layer->mute,
                                      layer->muted.load(std::memory_order_relaxed) ? 1.0 : 0.0);
            }
        }
    }
}

void Chain::let_rest(const DestinationValues& values, std::size_t first,
                     std::size_t frames) noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        auto* const stack = std::get_if<StackNode>(&entry);
        if (stack == nullptr) {
            continue;
        }
        const DestinationBlock at = values.at(stack->selector);
        for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
            const auto opens = [&]() noexcept EVENFLOW_REALTIME {
                const std::size_t looked_at = at.steady ? 1 : frames;
                for (std::size_t n = 0; n < looked_at; ++n) {
                    if (stack->is_instrument ? plays_at(layer->selector, at.at(n))
                                             : level_at(layer->selector, at.at(n)) > 0.0) {
                        return true;
                    }
                }
                return false;
            };
            const bool rested = layer->rests;
            layer->rests = layer->may_rest && !opens();
            if (layer->rests) {
                layer->chain.rest_notes();
                continue;
            }
            if (rested) {
                layer->chain.wake_notes(static_cast<std::uint32_t>(first));
            }
            layer->chain.let_rest(values, first, frames);
        }
    }
}

void Chain::rest_notes() noexcept EVENFLOW_REALTIME
{
    if (notes_ != nullptr) {
        notes_->rest();
    }
    for (Entry& entry : entries_) {
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.rest_notes();
            }
        }
    }
}

void Chain::wake_notes(std::uint32_t first) noexcept EVENFLOW_REALTIME
{
    if (notes_ != nullptr) {
        notes_->wake(first);
    }
    for (Entry& entry : entries_) {
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.wake_notes(first);
            }
        }
    }
}

bool Chain::notes_silent() const noexcept EVENFLOW_REALTIME
{
    if (notes_ != nullptr && !notes_->silent()) {
        return false;
    }
    return std::all_of(entries_.begin(), entries_.end(), [](const Entry& entry) {
        const auto* const stack = std::get_if<StackNode>(&entry);
        return stack == nullptr
               || std::ranges::all_of(stack->layers, [](const std::unique_ptr<LayerNode>& layer) {
                      return layer->chain.notes_silent();
                  });
    });
}

bool Chain::put_out_silence(const double* left, const double* right, std::size_t frames) const
    noexcept EVENFLOW_REALTIME
{
    if (!too_soft(left, frames) || !too_soft(right, frames)) {
        return false;
    }
    for (const Entry& entry : entries_) {
        if (const auto* const plugin = std::get_if<Plugin>(&entry)) {
            for (const Further& output : plugin->further) {
                if (output.played
                    && (!too_soft(output.left.data(), frames)
                        || !too_soft(output.right.data(), frames))) {
                    return false;
                }
            }
        } else if (const auto* const stack = std::get_if<StackNode>(&entry)) {
            // The sound of its Layers is in this one's; not what else they put out.
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (!layer->rests && !layer->chain.put_out_silence(left, right, frames)) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool Chain::plays_plugins() const noexcept EVENFLOW_REALTIME
{
    return live_ && std::any_of(entries_.begin(), entries_.end(), [](const Entry& entry) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        const auto* const stack = std::get_if<StackNode>(&entry);
        const auto* const effect = std::get_if<EffectNode>(&entry);
        return (plugin != nullptr && !plugin->skipped())
               || (effect != nullptr && effect->is_instrument())
               || (stack != nullptr && stack->enabled
                   && std::ranges::any_of(stack->layers,
                                          [](const std::unique_ptr<LayerNode>& layer) {
                                              return layer->chain.plays_plugins();
                                          }));
    });
}

bool Chain::needs_rounds() const noexcept EVENFLOW_REALTIME
{
    return live_ && std::any_of(entries_.begin(), entries_.end(), takes_rounds);
}

bool Chain::takes_rounds(const Entry& entry) noexcept EVENFLOW_REALTIME
{
    const auto* const plugin = std::get_if<Plugin>(&entry);
    const auto* const stack = std::get_if<StackNode>(&entry);
    return (plugin != nullptr && !plugin->skipped())
           || (stack != nullptr && needs_rounds(*stack));
}

bool Chain::needs_rounds(const StackNode& stack) noexcept EVENFLOW_REALTIME
{
    return stack.enabled
           && std::ranges::any_of(stack.layers, [](const std::unique_ptr<LayerNode>& layer) {
                  return !layer->rests && layer->chain.needs_rounds();
              });
}

bool Chain::has_missing() const noexcept EVENFLOW_REALTIME
{
    return std::any_of(entries_.begin(), entries_.end(), [](const Entry& entry) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        return plugin != nullptr && plugin->missing();
    });
}

std::size_t Chain::next_running(std::size_t from) const noexcept EVENFLOW_REALTIME
{
    for (; from < entries_.size(); ++from) {
        const auto* const plugin = std::get_if<Plugin>(&entries_[from]);
        const auto* const stack = std::get_if<StackNode>(&entries_[from]);
        if ((plugin != nullptr && plugin->runs()) || (stack != nullptr && needs_rounds(*stack))) {
            break;
        }
    }
    return from;
}

void Chain::run_hardware(EffectNode& instrument) noexcept EVENFLOW_REALTIME
{
    if (notes_ != nullptr) {
        const auto first = static_cast<std::uint32_t>(block_.first);
        const auto frames = static_cast<std::uint32_t>(block_.frames);
        if (instrument.enabled && port_notes_ != nullptr) {
            notes_->send(*port_notes_, first, frames, choices_, *block_.values);
        } else {
            notes_->skip(first, frames);
        }
        notes_sent_ = true;
    }
    instrument.process(*block_.values, block_.time, block_.left, block_.right, block_.frames,
                       block_.fade_frames, false, block_.inputs);
    if (block_.dry_left != nullptr) {
        std::copy_n(block_.left, block_.frames, block_.dry_left);
        std::copy_n(block_.right, block_.frames, block_.dry_right);
    }
}

void Chain::run_effects_to(std::size_t end) noexcept EVENFLOW_REALTIME
{
    for (; place_ < end; ++place_) {
        if (auto* const effect = std::get_if<EffectNode>(&entries_[place_])) {
            if (effect->is_instrument()) {
                run_hardware(*effect);
            } else {
                effect->process(*block_.values, block_.time, block_.left, block_.right,
                                block_.frames, block_.fade_frames, block_.listened == effect->id,
                                block_.inputs);
            }
            if (effect->enabled) {
                measure(place_);
            }
        } else if (auto* const stack = std::get_if<StackNode>(&entries_[place_])) {
            run_stack(*stack);
            if (stack->enabled) {
                measure(place_);
            }
        }
    }
}

void Chain::run_stack(StackNode& stack) noexcept EVENFLOW_REALTIME
{
    if (stack.enabled) {
        begin_stack(stack);
        end_stack(stack);
        return;
    }
    // What reaches it goes on; its Layers move on through silence.
    for (const std::unique_ptr<LayerNode>& layer : stack.layers) {
        layer->chain.skip(*block_.values, block_.time, block_.frames, block_.fade_frames);
        layer->meter.configure(stack.meter_slot_frames);
        layer->meter.add_silence(block_.frames);
        layer->level.publish(layer->meter.take());
    }
}

bool Chain::any_solo(const StackNode& stack) noexcept EVENFLOW_REALTIME
{
    return std::ranges::any_of(stack.layers, [](const std::unique_ptr<LayerNode>& layer) {
        return layer->solo.load(std::memory_order_relaxed);
    });
}

void Chain::open_input(const StackNode& stack, LayerNode& layer, const DestinationValues& values,
                       double* left, double* right, std::size_t frames,
                       std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    const DestinationBlock at = values.at(stack.selector);
    GainRamp& input = layer.input;
    if (stack.is_instrument) {
        layer.closed = true;
        for (std::size_t n = 0; n < (at.steady ? 1 : frames) && layer.closed; ++n) {
            layer.closed = !plays_at(layer.selector, at.at(n));
        }
        return;
    }
    double value = at.at(0);
    input.set_target(level_at(layer.selector, value), fade_frames);
    if (at.steady && (input.settled() || left == nullptr)) {
        input.advance(frames);
        layer.closed = input.settled() && input.value() == 0.0;
        if (layer.closed && left != nullptr) {
            std::fill_n(left, frames, 0.0);
            std::fill_n(right, frames, 0.0);
        } else if (left != nullptr && input.value() != 1.0) {
            for (std::size_t n = 0; n < frames; ++n) {
                left[n] *= input.value();
                right[n] *= input.value();
            }
        }
        return;
    }
    bool open = false;
    for (std::size_t n = 0; n < frames; ++n) {
        if (at.at(n) != value) {
            value = at.at(n);
            input.set_target(level_at(layer.selector, value), fade_frames);
        }
        const double level = input.next();
        open = open || level != 0.0;
        if (left != nullptr) {
            left[n] *= level;
            right[n] *= level;
        }
    }
    layer.closed = !open && input.settled();
}

void Chain::skip_layer(const StackNode& stack, LayerNode& layer, const DestinationValues& values,
                       const ModulationTime& time, std::size_t frames, std::size_t fade_frames,
                       bool any_solo) noexcept EVENFLOW_REALTIME
{
    open_input(stack, layer, values, nullptr, nullptr, frames, fade_frames);
    layer.chain.skip(values, time, frames, fade_frames);
    layer.align.skip(frames);
    layer.strip.skip(frames, {.let = !any_solo || layer.solo.load(std::memory_order_relaxed),
                              .ramp_frames = fade_frames});
    layer.meter.configure(stack.meter_slot_frames);
    layer.meter.add_silence(frames);
    layer.level.publish(layer.meter.take());
}

void Chain::begin_stack(StackNode& stack) noexcept EVENFLOW_REALTIME
{
    stack.active = true;
    const bool soloed = any_solo(stack);
    for (const std::unique_ptr<LayerNode>& layer : stack.layers) {
        layer->more = false;
        if (layer->rests) {
            skip_layer(stack, *layer, *block_.values, block_.time, block_.frames,
                       block_.fade_frames, soloed);
            continue;
        }
        std::copy_n(block_.left, block_.frames, layer->left.data());
        std::copy_n(block_.right, block_.frames, layer->right.data());
        open_input(stack, *layer, *block_.values, layer->left.data(), layer->right.data(),
                   block_.frames, block_.fade_frames);
        ChainBlock block = block_;
        block.left = layer->left.data();
        block.right = layer->right.data();
        block.dry_left = nullptr;
        block.dry_right = nullptr;
        layer->chain.begin(block);
        if (state_ == State::silent) {
            layer->chain.fall_silent();
        }
        layer->more = layer->chain.needs_rounds();
    }
}

bool Chain::send_to_layers(StackNode& stack, BlockSandboxes& sandboxes) noexcept
    EVENFLOW_REALTIME
{
    bool any = false;
    for (const std::unique_ptr<LayerNode>& layer : stack.layers) {
        if (layer->more) {
            layer->more = layer->chain.send_next(sandboxes);
            any = any || layer->more || layer->chain.sent_;
        }
    }
    sent_ = sent_ || any;
    return any;
}

void Chain::end_stack(StackNode& stack) noexcept EVENFLOW_REALTIME
{
    stack.active = false;
    if (stack.layers.empty()) {
        return; // the sound goes on as it came (STK-5)
    }
    const std::size_t frames = block_.frames;
    // Soloing a Layer silences the others of its Stack, and nothing else (STK-11).
    const bool soloed = any_solo(stack);
    std::fill_n(block_.left, frames, 0.0);
    std::fill_n(block_.right, frames, 0.0);
    for (const std::unique_ptr<LayerNode>& layer : stack.layers) {
        if (layer->rests) {
            continue;
        }
        layer->chain.finish();
        double* const left = layer->left.data();
        double* const right = layer->right.data();
        const bool silent = layer->closed && layer->chain.put_out_silence(left, right, frames);
        layer->silent_frames = silent ? layer->silent_frames + frames : 0;
        layer->align.process({left, right}, frames, block_.fade_frames);
        // It has rung out: our own effects say so of themselves, a plugin cannot.
        layer->may_rest = silent && !layer->chain.rings() && layer->align.drained()
                          && !layer->chain.holds(block_.listened)
                          && (!layer->chain.plays_plugins()
                              || (layer->silent_frames >= stack.rest_after
                                  && layer->chain.notes_silent()));
        layer->strip.work_out(
            frames, {.let = !soloed || layer->solo.load(std::memory_order_relaxed),
                     .ramp_frames = block_.fade_frames});
        layer->meter.configure(stack.meter_slot_frames);
        if (layer->strip.state() == StripGains::State::silent) {
            layer->meter.add_silence(frames);
        }
        // Summed in 64 bits (SIG-4).
        layer->strip.apply([&](auto left_gain, auto right_gain) noexcept EVENFLOW_REALTIME {
            for (std::size_t n = 0; n < frames; ++n) {
                left[n] *= left_gain(n);
                right[n] *= right_gain(n);
                block_.left[n] += left[n];
                block_.right[n] += right[n];
            }
            layer->meter.add(left, right, frames);
        });
        layer->level.publish(layer->meter.take());
    }
    if (stack.is_instrument && block_.dry_left != nullptr) {
        std::copy_n(block_.left, frames, block_.dry_left);
        std::copy_n(block_.right, frames, block_.dry_right);
    }
}

void Chain::take_output() noexcept EVENFLOW_REALTIME
{
    // Floats, exact in 64 bits (PLG-11).
    const Sandbox& sandbox = tail_->sandbox();
    std::copy_n(sandbox.output(tail_->slot(), 0), block_.frames, block_.left);
    std::copy_n(sandbox.output(tail_->slot(), 1), block_.frames, block_.right);
    if (SideInput* const side = std::exchange(heard_, nullptr)) {
        for (std::size_t n = 0; n < block_.frames; ++n) {
            const double part = side->listening.next();
            block_.left[n] += part * (side->left[n] - block_.left[n]);
            block_.right[n] += part * (side->right[n] - block_.right[n]);
        }
    }
}

void Chain::take_sides() noexcept EVENFLOW_REALTIME
{
    if (instrument_ != nullptr && block_.dry_left != nullptr) {
        const Sandbox& sandbox = instrument_->sandbox();
        std::copy_n(sandbox.output(instrument_->slot(), 0), block_.frames, block_.dry_left);
        std::copy_n(sandbox.output(instrument_->slot(), 1), block_.frames, block_.dry_right);
    }
    if (instrument_ != nullptr && notes_ != nullptr) {
        notes_->end(instrument_->sandbox().ended_notes(instrument_->slot()));
    }
    instrument_ = nullptr;
    for (std::size_t entry = 0; entry < entries_.size(); ++entry) {
        auto* const plugin = std::get_if<Plugin>(&entries_[entry]);
        if (plugin == nullptr || !std::exchange(plugin->sent, false)) {
            continue;
        }
        const float* const left = plugin->hosted->sandbox().output(plugin->hosted->slot(), 0);
        const float* const right = plugin->hosted->sandbox().output(plugin->hosted->slot(), 1);
        DeviceLevel& level = *levels_[entry];
        level.meter.configure(meter_slot_frames_);
        level.meter.add_each(
            block_.frames,
            [left](std::size_t n) noexcept EVENFLOW_REALTIME { return static_cast<double>(left[n]); },
            [right](std::size_t n) noexcept EVENFLOW_REALTIME { return static_cast<double>(right[n]); });
        level.measured = true;
        if (!plugin->sent_to) {
            continue;
        }
        const Sandbox& sandbox = plugin->hosted->sandbox();
        std::uint32_t place = *std::exchange(plugin->sent_to, std::nullopt);
        for (Further& output : plugin->further) {
            std::copy_n(sandbox.further_output(place, 0), block_.frames, output.left.data());
            std::copy_n(sandbox.further_output(place, 1), block_.frames, output.right.data());
            output.played = true;
            ++place;
        }
    }
}

void Chain::forget_further() noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        if (auto* const plugin = std::get_if<Plugin>(&entry)) {
            plugin->sent_to = std::nullopt;
            plugin->sent = false;
            for (Further& output : plugin->further) {
                output.played = false;
            }
        }
    }
}

bool Chain::takes(PluginOutput output) const noexcept EVENFLOW_REALTIME
{
    const Plugin* const from = plugin(output.device);
    return from != nullptr
           && std::ranges::find(from->further, output.number, &Further::number)
                  != from->further.end();
}

Chain::Sound Chain::further_output(PluginOutput output) const noexcept EVENFLOW_REALTIME
{
    if (const Plugin* const from = plugin(output.device)) {
        for (const Further& each : from->further) {
            if (each.number == output.number && each.played) {
                return {each.left.data(), each.right.data()};
            }
        }
    }
    return {};
}

void Chain::fall_silent() noexcept EVENFLOW_REALTIME
{
    state_ = State::silent;
    heard_ = nullptr;
    if (notes_ != nullptr && !notes_sent_) {
        notes_->skip(static_cast<std::uint32_t>(block_.first),
                     static_cast<std::uint32_t>(block_.frames));
    }
}

void Chain::begin(const ChainBlock& block) noexcept EVENFLOW_REALTIME
{
    block_ = block;
    state_ = State::playing;
    place_ = 0;
    tail_ = nullptr;
    in_ = nullptr;
    instrument_ = nullptr;
    heard_ = nullptr;
    notes_sent_ = false;
    sent_ = false;
    forget_further();
    if (block.dry_left != nullptr) {
        std::copy_n(block.left, block.frames, block.dry_left);
        std::copy_n(block.right, block.frames, block.dry_right);
    }
    if (!needs_rounds()) {
        run_effects_to(entries_.size());
        return;
    }
    // Up to the first that should run, whether it can or not: what comes after one
    // that is missing has silence to play on.
    const auto first = std::find_if(entries_.begin(), entries_.end(), takes_rounds);
    run_effects_to(static_cast<std::size_t>(first - entries_.begin()));
    if (has_missing()) {
        fall_silent();
    }
}

bool Chain::send_next(BlockSandboxes& sandboxes) noexcept EVENFLOW_REALTIME
{
    in_ = nullptr;
    sent_ = false;
    take_sides();
    if (state_ != State::playing) {
        return false;
    }
    // A Stack whose Layers are in the rounds has its turn until they are done.
    if (auto* const stack =
            place_ < entries_.size() ? std::get_if<StackNode>(&entries_[place_]) : nullptr;
        stack != nullptr && stack->active) {
        if (send_to_layers(*stack, sandboxes)) {
            return true;
        }
        end_stack(*stack);
        measure(place_);
        ++place_;
    }
    const std::size_t head = next_running(place_);
    if (head == entries_.size()) {
        return false;
    }
    if (auto* const stack = std::get_if<StackNode>(&entries_[head])) {
        // Its Layers take the block's sound.
        if (tail_ != nullptr) {
            take_output();
            tail_ = nullptr;
        }
        run_effects_to(head);
        begin_stack(*stack);
        const bool layers = send_to_layers(*stack, sandboxes);
        return layers || next_running(place_ + 1) != entries_.size();
    }
    Sandbox* const sandbox =
        sandboxes.open(std::get_if<Plugin>(&entries_[head])->hosted->sandbox());
    if (sandbox == nullptr) {
        fall_silent(); // it is late (PLG-12)
        return false;
    }
    const auto& values = *block_.values;
    const std::size_t frames = block_.frames;
    // The run takes in the block's sound, or straight what the run before put out,
    // floats as they are. Effects of ours in between are run on the block's, and so is a
    // sidechain that is heard in place of what that put out.
    const HostedPlugin* before = tail_;
    const bool effects_between =
        std::any_of(entries_.begin() + static_cast<std::ptrdiff_t>(place_),
                    entries_.begin() + static_cast<std::ptrdiff_t>(head), [](const Entry& entry) {
                        return std::holds_alternative<EffectNode>(entry);
                    });
    if (before != nullptr && (effects_between || heard_ != nullptr)) {
        take_output();
        before = nullptr;
    }
    run_effects_to(head);
    for (bool is_head = true; place_ < entries_.size(); ++place_) {
        auto* const plugin = std::get_if<Plugin>(&entries_[place_]);
        if (plugin == nullptr) {
            break;
        }
        if (!plugin->runs()) {
            continue; // what reaches it goes on to the next
        }
        HostedPlugin& hosted = *plugin->hosted;
        if (&hosted.sandbox() != sandbox) {
            break;
        }
        const SandboxSlot slot = hosted.slot();
        sandbox->add_to_block(slot, !is_head, hosted.take_reset());
        plugin->sent = true;
        if (block_.transport != nullptr) {
            std::array<PluginTransport, Sandbox::transport_capacity> told{};
            const std::size_t count = block_.transport->tell(
                block_.ago + static_cast<std::int64_t>(plugin->lateness),
                static_cast<std::uint32_t>(frames), told);
            sandbox->tell_transport(std::span(told).first(count));
        }
        if (plugin->wanted != 0) {
            plugin->sent_to = sandbox->want_outputs(plugin->wanted);
        }
        if (is_head) {
            float* const left = sandbox->input(slot, 0);
            float* const right = sandbox->input(slot, 1);
            if (before != nullptr) {
                std::copy_n(before->sandbox().output(before->slot(), 0), frames, left);
                std::copy_n(before->sandbox().output(before->slot(), 1), frames, right);
            } else {
                for (std::size_t n = 0; n < frames; ++n) {
                    left[n] = static_cast<float>(block_.left[n]);
                    right[n] = static_cast<float>(block_.right[n]);
                }
            }
        }
        if (plugin->is_instrument && notes_ != nullptr) {
            notes_->send(*sandbox, slot, static_cast<std::uint32_t>(block_.first),
                         static_cast<std::uint32_t>(frames), choices_, values);
            notes_sent_ = true;
        }
        hosted.parameters().send(*sandbox, slot, plugin->modulated, values, frames,
                                 plugin->is_instrument ? notes_.get() : nullptr);
        instrument_ = plugin->is_instrument ? &hosted : instrument_;
        tail_ = &hosted;
        is_head = false;
        if (plugin->side != nullptr) {
            send_side(hosted, *plugin->side,
                      plugin->has_source && block_.listened == plugin->id);
            if (heard_ != nullptr) {
                ++place_; // what comes after it takes its turn on what is heard
                break;
            }
        }
    }
    in_ = sandbox;
    sent_ = true;
    return next_running(place_) != entries_.size();
}

void Chain::late(const Sandbox& sandbox) noexcept EVENFLOW_REALTIME
{
    // Only the Layers that ran in it fall silent.
    if (auto* const stack =
            place_ < entries_.size() ? std::get_if<StackNode>(&entries_[place_]) : nullptr;
        stack != nullptr && stack->active) {
        for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
            layer->chain.late(sandbox);
        }
    }
    if (in_ == &sandbox) {
        instrument_ = nullptr;
        for (Entry& entry : entries_) {
            if (auto* const plugin = std::get_if<Plugin>(&entry)) {
                plugin->sent_to = std::nullopt;
                plugin->sent = false;
            }
        }
        fall_silent();
    }
}

void Chain::finish() noexcept EVENFLOW_REALTIME
{
    take_sides();
    if (state_ == State::silent) {
        std::fill_n(block_.left, block_.frames, 0.0);
        std::fill_n(block_.right, block_.frames, 0.0);
    } else if (tail_ != nullptr) {
        take_output();
    }
    if (auto* const stack =
            place_ < entries_.size() ? std::get_if<StackNode>(&entries_[place_]) : nullptr;
        stack != nullptr && stack->active) {
        end_stack(*stack);
        measure(place_);
        ++place_;
    }
    run_effects_to(entries_.size());
    publish_levels(block_.frames);
    state_ = State::idle;
    in_ = nullptr;
}

bool Chain::rings() const noexcept EVENFLOW_REALTIME
{
    return std::any_of(entries_.begin(), entries_.end(), [](const Entry& entry) {
        const auto* const effect = std::get_if<EffectNode>(&entry);
        const auto* const stack = std::get_if<StackNode>(&entry);
        return (effect != nullptr && effect->rings())
               || (stack != nullptr
                   && std::ranges::any_of(stack->layers,
                                          [](const std::unique_ptr<LayerNode>& layer) {
                                              return layer->chain.rings()
                                                     || !layer->align.drained();
                                          }));
    });
}

void Chain::skip(const DestinationValues& values, const ModulationTime& time,
                 std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    forget_further();
    for (Entry& entry : entries_) {
        auto* const effect = std::get_if<EffectNode>(&entry);
        if (effect != nullptr) {
            effect->skip(values, time, frames, fade_frames);
        } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
            const bool soloed = any_solo(*stack);
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                skip_layer(*stack, *layer, values, time, frames, fade_frames, soloed);
            }
        }
    }
    publish_levels(frames);
}

bool Chain::take_over_from(Chain& old) noexcept EVENFLOW_REALTIME
{
    const bool shared = take_plugins_from(old);
    if (old.plays_notes() && !shared) {
        return false;
    }
    old.retire();
    take_sound_from(old);
    return true;
}

bool Chain::take_plugins_from(Chain& old) noexcept EVENFLOW_REALTIME
{
    bool shared = false;
    for (Entry& entry : entries_) {
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                shared = layer->chain.take_plugins_from(old) || shared;
            }
        }
        if (auto* const effect = std::get_if<EffectNode>(&entry);
            effect != nullptr && effect->is_instrument()) {
            shared = old.effect_node(effect->id) != nullptr || shared;
            if (InstrumentNotes* const notes =
                    notes_ != nullptr ? old.notes_of(effect->id) : nullptr) {
                *notes_ = *notes;
                notes_->wake(0);
            }
        }
        auto* const plugin = std::get_if<Plugin>(&entry);
        if (plugin == nullptr) {
            continue;
        }
        if (Plugin* const before = old.plugin(plugin->id)) {
            plugin->reported = before->reported;
            if (plugin->side != nullptr && before->side != nullptr) {
                plugin->side->listening = before->side->listening;
                plugin->side->delay.take_over_from(before->side->delay);
            }
        }
        if (plugin->hosted != nullptr && old.runs(*plugin->hosted)) {
            shared = true;
            if (InstrumentNotes* const notes =
                    plugin->is_instrument ? old.notes_of(*plugin->hosted) : nullptr) {
                *notes_ = *notes;
                notes_->wake(0); // it may rest again once it has played a block here
            }
        }
    }
    return shared;
}

void Chain::take_sound_from(Chain& old) noexcept EVENFLOW_REALTIME
{
    for (std::size_t place = 0; place < entries_.size(); ++place) {
        if (DeviceLevel* const before = old.level_of(id_of(entries_[place]))) {
            levels_[place]->meter = before->meter;
            levels_[place]->level = std::move(before->level);
        }
    }
    for (Entry& entry : entries_) {
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (LayerNode* const previous = old.layer(layer->id)) {
                    layer->input = previous->input;
                    layer->silent_frames = previous->silent_frames;
                    layer->align.take_over_from(previous->align);
                    layer->strip.take_over_from(previous->strip);
                    layer->meter = previous->meter;
                    layer->level = std::move(previous->level);
                }
                layer->chain.take_sound_from(old);
            }
        } else if (auto* const effect = std::get_if<EffectNode>(&entry)) {
            if (EffectNode* const before = old.effect_node(effect->id)) {
                effect->take_over_from(*before);
            } else {
                effect->come_in();
            }
        }
    }
}

bool Chain::runs(const HostedPlugin& hosted) const noexcept EVENFLOW_REALTIME
{
    for (const Entry& entry : entries_) {
        if (const auto* const plugin = std::get_if<Plugin>(&entry)) {
            if (plugin->hosted.get() == &hosted) {
                return true;
            }
        } else if (const auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (layer->chain.runs(hosted)) {
                    return true;
                }
            }
        }
    }
    return false;
}

InstrumentNotes* Chain::notes_of(DeviceId hardware) noexcept EVENFLOW_REALTIME
{
    if (notes_ != nullptr && notes_->play(hardware)) {
        return notes_.get();
    }
    for (Entry& entry : entries_) {
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (InstrumentNotes* const found = layer->chain.notes_of(hardware)) {
                    return found;
                }
            }
        }
    }
    return nullptr;
}

InstrumentNotes* Chain::notes_of(const HostedPlugin& plugin) noexcept EVENFLOW_REALTIME
{
    if (notes_ != nullptr && notes_->play(&plugin)) {
        return notes_.get();
    }
    for (Entry& entry : entries_) {
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                if (InstrumentNotes* const found = layer->chain.notes_of(plugin)) {
                    return found;
                }
            }
        }
    }
    return nullptr;
}

void Chain::retire() noexcept EVENFLOW_REALTIME
{
    live_ = false;
    for (Entry& entry : entries_) {
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.retire();
            }
        }
    }
}

} // namespace evenflow::engine
