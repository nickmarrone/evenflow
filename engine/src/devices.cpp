// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/devices.hpp>

#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace evenflow::engine {
namespace {

// Counts what a kind's settings hold outside the Device itself.
class HeldBytes {
public:
    void output(std::string_view, const std::optional<std::string>& name) noexcept
    {
        if (name) {
            hold(*name);
        }
    }
    void table(std::string_view key, const std::optional<std::string>& name) noexcept
    {
        output(key, name);
    }
    void name(std::string_view, const std::string& text) noexcept { hold(text); }
    void text(std::string_view, const std::string& text) noexcept { hold(text); }
    void own_name(std::string_view, const std::string& text) noexcept
    {
        if (!text.empty()) { // as most are
            hold(text);
        }
    }

    template <typename Item>
    void each(std::string_view, const std::vector<Item>& items, std::size_t) noexcept
    {
        bytes += items.capacity() * sizeof(Item);
        for (const Item& item : items) {
            Item::describe(item, *this);
        }
    }
    void id(std::string_view, int) noexcept
    {
    }
    template <typename Item>
    void any(std::string_view key, const std::vector<Item>& items, std::size_t most) noexcept
    {
        if (!items.empty()) {
            each(key, items, most);
        }
    }

    void parameters(std::string_view, const std::vector<std::uint32_t>& ids, std::size_t) noexcept
    {
        bytes += ids.capacity() * sizeof(std::uint32_t);
    }

    void effect(std::string_view, EffectKind, const std::vector<double>& values) noexcept
    {
        bytes += values.capacity() * sizeof(double);
    }

    // The rest are held in the Device.
    template <typename... Rest>
    void number(const Rest&...) const noexcept {}
    template <typename... Rest>
    void level(const Rest&...) const noexcept {}
    template <typename... Rest>
    void whole(const Rest&...) const noexcept {}
    template <typename... Rest>
    void choice(const Rest&...) const noexcept {}
    template <typename... Rest>
    void word(const Rest&...) const noexcept {}
    void flag(std::string_view, bool, bool) const noexcept {}
    void sidechain(std::string_view, const Sidechain&) const noexcept {}

    std::size_t bytes = 0;

private:
    void hold(const std::string& text) noexcept { bytes += text.capacity() + 1; }
};

} // namespace

const Device* find_device(const std::vector<Device>& devices, DeviceId wanted) noexcept
{
    return find_device(const_cast<std::vector<Device>&>(devices), wanted);
}

Device* find_device(std::vector<Device>& devices, DeviceId wanted) noexcept
{
    std::vector<Device>* const chain = chain_holding(devices, wanted);
    if (chain == nullptr) {
        return nullptr;
    }
    const auto found = std::ranges::find(*chain, wanted, id_of);
    return &*found;
}

std::vector<Device>* chain_holding(std::vector<Device>& devices, DeviceId wanted) noexcept
{
    for (Device& device : devices) {
        if (id_of(device) == wanted) {
            return &devices;
        }
        if (auto* const stack = std::get_if<StackDevice>(&device)) {
            for (Layer& layer : stack->layers) {
                if (std::vector<Device>* const found = chain_holding(layer.devices, wanted)) {
                    return found;
                }
            }
        }
    }
    return nullptr;
}

const Layer* find_layer(const std::vector<Device>& devices, LayerId wanted) noexcept
{
    return find_layer(const_cast<std::vector<Device>&>(devices), wanted);
}

Layer* find_layer(std::vector<Device>& devices, LayerId wanted) noexcept
{
    StackDevice* const stack = stack_holding(devices, wanted);
    if (stack == nullptr) {
        return nullptr;
    }
    return &*std::ranges::find(stack->layers, wanted, &Layer::id);
}

const Macro* find_macro(const std::vector<Device>& devices, MacroId wanted) noexcept
{
    return find_macro(const_cast<std::vector<Device>&>(devices), wanted);
}

Macro* find_macro(std::vector<Device>& devices, MacroId wanted) noexcept
{
    Macro* found = nullptr;
    for_each_device(devices, [&found, wanted](Device& device) noexcept {
        if (auto* const stack = std::get_if<StackDevice>(&device)) {
            const auto place = std::ranges::find(stack->macros, wanted, &Macro::id);
            if (place != stack->macros.end()) {
                found = &*place;
            }
        }
    });
    return found;
}

StackDevice* stack_holding(std::vector<Device>& devices, LayerId wanted) noexcept
{
    for (Device& device : devices) {
        auto* const stack = std::get_if<StackDevice>(&device);
        if (stack == nullptr) {
            continue;
        }
        for (Layer& layer : stack->layers) {
            if (layer.id == wanted) {
                return stack;
            }
            if (StackDevice* const found = stack_holding(layer.devices, wanted)) {
                return found;
            }
        }
    }
    return nullptr;
}

StackDevice StackDevice::of(StackRole role)
{
    return {.id = {},
            .role = role,
            .name = role == StackRole::instrument ? "Instrument Stack" : "Effect Stack",
            .colour = {},
            .enabled = true,
            .macros = std::vector<Macro>(Macro::new_count),
            .layers = {}};
}

DeviceId id_of(const Device& device) noexcept
{
    return std::visit([](const auto& kind) { return kind.id; }, device);
}

const Sidechain* sidechain_of(const Device& device) noexcept
{
    if (const auto* const plugin = std::get_if<PluginDevice>(&device)) {
        return &plugin->sidechain;
    }
    const auto* const effect = std::get_if<EffectDevice>(&device);
    return effect != nullptr && effect_type(effect->effect).sidechain ? &effect->sidechain
                                                                       : nullptr;
}

Sidechain* sidechain_of(Device& device) noexcept
{
    return const_cast<Sidechain*>(sidechain_of(std::as_const(device)));
}

void set_id(Device& device, DeviceId id) noexcept
{
    std::visit([id](auto& kind) { kind.id = id; }, device);
}

EffectDevice audio_input_of(const PitchGateDevice& device)
{
    EffectDevice input = EffectDevice::of(EffectKind::hardware_instrument);
    input.id = device.id;
    input.values[HardwareInstrumentSetting::gain] = device.input_gain_db;
    input.values[HardwareInstrumentSetting::time] = device.input_time_ms;
    input.cables.input = device.audio_input;
    return input;
}

bool takes_instrument_position(const Device& device) noexcept
{
    if (const auto* const effect = std::get_if<EffectDevice>(&device)) {
        return effect_type(effect->effect).instrument;
    }
    if (const auto* const plugin = std::get_if<PluginDevice>(&device)) {
        return plugin->role == PluginRole::instrument;
    }
    if (const auto* const stack = std::get_if<StackDevice>(&device)) {
        return stack->role == StackRole::instrument;
    }
    return std::holds_alternative<PitchGateDevice>(device);
}

bool is_midi_effect(const Device& device) noexcept
{
    const auto* const effect = std::get_if<EffectDevice>(&device);
    return effect != nullptr && effect_type(effect->effect).notes;
}

std::size_t instrument_place(const std::vector<Device>& devices) noexcept
{
    return static_cast<std::size_t>(std::ranges::find_if_not(devices, is_midi_effect)
                                    - devices.begin());
}

const Device* instrument_in(const std::vector<Device>& devices) noexcept
{
    const std::size_t place = instrument_place(devices);
    return place < devices.size() && takes_instrument_position(devices[place]) ? &devices[place]
                                                                               : nullptr;
}

bool instrument_position_taken(const std::vector<Device>& devices) noexcept
{
    return instrument_in(devices) != nullptr;
}

void check_settings(const Device& device)
{
    const auto limits = detail::project_limits();
    std::visit(
        [&limits](const auto& kind) {
            std::remove_cvref_t<decltype(kind)>::describe(kind, limits);
        },
        device);
    // One that has no sidechain is never told to listen to anything.
    const auto* const effect = std::get_if<EffectDevice>(&device);
    if (effect != nullptr && !effect->other.empty()) {
        limits.effect("effect", effect->effect, effect->other);
    }
    if (effect != nullptr && sidechain_of(device) == nullptr && effect->sidechain != Sidechain{}) {
        throw std::invalid_argument("Project: the " + std::string(effect_type(effect->effect).name)
                                    + " has no sidechain");
    }
    if (effect != nullptr && !effect_type(effect->effect).hardware
        && effect->cables != HardwareCables{}) {
        throw std::invalid_argument("Project: the " + std::string(effect_type(effect->effect).name)
                                    + " is not joined to anything");
    }
    const auto* const stack = std::get_if<StackDevice>(&device);
    if (stack == nullptr) {
        return;
    }
    if (stack->macros.size() > Macro::max_count) {
        throw std::invalid_argument("Project: a Stack has at most 16 Macros");
    }
    for (const Macro& macro : stack->macros) {
        for (const double value : {macro.value, macro.default_value}) {
            if (!(value >= 0.0 && value <= 1.0)) {
                throw std::invalid_argument("Project: a Macro's value is from 0 to 1");
            }
        }
    }
    for (const Layer& layer : stack->layers) {
        const MixerStrip& strip = layer.strip;
        if (std::isnan(strip.volume_db) || strip.volume_db > MixerStrip::max_volume_db) {
            throw std::invalid_argument("Project: a Layer's volume is at most +6 dB");
        }
        if (!(strip.pan >= MixerStrip::min_pan && strip.pan <= MixerStrip::max_pan)) {
            throw std::invalid_argument("Project: a Layer's pan is from -1 to +1");
        }
        if (strip.solo_safe) {
            throw std::invalid_argument("Project: a Layer is never solo safe");
        }
        if (!layer.zones.valid()) {
            throw std::invalid_argument("Project: a Layer's zones go from a lowest key or "
                                        "velocity to a highest, and their fades fit in them");
        }
        if (!layer.selector.valid(0)) {
            throw std::invalid_argument("Project: a Layer's selector zone goes from a lowest "
                                        "value to a highest, and its fades fit in it");
        }
        if (stack->role == StackRole::effect && layer.zones != NoteZones{}) {
            throw std::invalid_argument("Project: a Layer of an Effect Stack takes no notes");
        }
        for (const Device& inner : layer.devices) {
            if (takes_instrument_position(inner)) {
                if (stack->role == StackRole::effect) {
                    throw std::invalid_argument("Project: an Effect Stack holds no Instrument");
                }
                if (&inner != instrument_in(layer.devices)) {
                    throw std::invalid_argument(
                        "Project: a Layer has one Instrument, before its effects");
                }
            }
            if (is_midi_effect(inner)) {
                if (stack->role == StackRole::effect) {
                    throw std::invalid_argument("Project: an Effect Stack holds no MIDI effects");
                }
                if (&inner >= layer.devices.data() + instrument_place(layer.devices)) {
                    throw std::invalid_argument(
                        "Project: MIDI effects stand first in the chain of a Layer");
                }
            }
            check_settings(inner);
        }
    }
}

std::size_t extra_bytes_of(const Device& device) noexcept
{
    HeldBytes held;
    std::visit(
        [&held](const auto& kind) { std::remove_cvref_t<decltype(kind)>::describe(kind, held); },
        device);
    if (const auto* const effect = std::get_if<EffectDevice>(&device)) {
        held.bytes += effect->other.capacity() * sizeof(double);
    }
    if (const auto* const stack = std::get_if<StackDevice>(&device)) {
        held.bytes += stack->macros.capacity() * sizeof(Macro);
        for (const Macro& macro : stack->macros) {
            held.bytes += macro.name.capacity() + 1;
        }
        held.bytes += stack->modulators.capacity() * sizeof(Modulator);
        for (const Modulator& modulator : stack->modulators) {
            held.bytes += modulator.name.capacity() + 1;
        }
        held.bytes += stack->layers.capacity() * sizeof(Layer);
        for (const Layer& layer : stack->layers) {
            held.bytes += layer.name.capacity() + 1 + layer.devices.capacity() * sizeof(Device);
            for (const Device& inner : layer.devices) {
                held.bytes += extra_bytes_of(inner);
            }
        }
    }
    return held.bytes;
}

} // namespace evenflow::engine
