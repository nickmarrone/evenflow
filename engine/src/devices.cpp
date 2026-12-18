// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/devices.hpp>

#include "setting_limits.hpp"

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
    void name(std::string_view, const std::string& text) noexcept { hold(text); }
    void text(std::string_view, const std::string& text) noexcept { hold(text); }

    template <typename Item>
    void each(std::string_view, const std::vector<Item>& items, std::size_t) noexcept
    {
        bytes += items.capacity() * sizeof(Item);
        for (const Item& item : items) {
            Item::describe(item, *this);
        }
    }

    void effect(std::string_view, EffectKind, const std::vector<double>& values) noexcept
    {
        bytes += values.capacity() * sizeof(double);
    }

    // The rest are held in the Device.
    template <typename... Rest>
    void number(const Rest&...) const noexcept {}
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

bool takes_instrument_position(const Device& device) noexcept
{
    const auto* const plugin = std::get_if<PluginDevice>(&device);
    return plugin != nullptr ? plugin->role == PluginRole::instrument
                             : std::holds_alternative<PitchGateDevice>(device);
}

void check_settings(const Device& device)
{
    const detail::SettingLimits limits([](std::string_view, const std::string& message) {
        throw std::invalid_argument("Project: " + message);
    });
    std::visit(
        [&limits](const auto& kind) {
            std::remove_cvref_t<decltype(kind)>::describe(kind, limits);
        },
        device);
    // One that has no sidechain is never told to listen to anything.
    const auto* const effect = std::get_if<EffectDevice>(&device);
    if (effect != nullptr && sidechain_of(device) == nullptr && effect->sidechain != Sidechain{}) {
        throw std::invalid_argument("Project: the " + std::string(effect_type(effect->effect).name)
                                    + " has no sidechain");
    }
}

std::size_t extra_bytes_of(const Device& device) noexcept
{
    HeldBytes held;
    std::visit(
        [&held](const auto& kind) { std::remove_cvref_t<decltype(kind)>::describe(kind, held); },
        device);
    return held.bytes;
}

} // namespace evenflow::engine
