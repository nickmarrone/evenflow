// SPDX-License-Identifier: AGPL-3.0-or-later

#include "effect_node.hpp"

#include "finite.hpp"

#include <algorithm>
#include <utility>

namespace evenflow::engine {

EffectNode::EffectNode(const EffectDevice& device, double device_rate,
                       DestinationValues& destinations)
    : id(device.id),
      type(&effect_type(device.effect)),
      enabled(device.enabled),
      sample_rate(device_rate),
      bases(device.values.size()),
      values(device.values.size())
{
    const std::span<const EffectSetting> table = type->settings;
    for (std::size_t n = 0; n < table.size(); ++n) {
        settings.push_back(destinations.add(EffectSettingDestination{device.id, n},
                                            table[n].range()));
    }
    playing.effect = make_built_in_effect(device.effect, device_rate,
                                          static_cast<std::uint64_t>(device.id));
    set(device);
}

void EffectNode::set(const EffectDevice& device) noexcept
{
    const std::span<const EffectSetting> table = type->settings;
    for (std::size_t n = 0; n < bases.size(); ++n) {
        bases[n].store(table[n].base_of(device.values[n]), std::memory_order_relaxed);
    }
}

void EffectNode::reserve_block(std::size_t frames)
{
    if (dry_left.size() < frames) {
        dry_left.assign(frames, 0.0);
        dry_right.assign(frames, 0.0);
    }
}

void EffectNode::set_bases(DestinationValues& destinations) const noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < settings.size(); ++n) {
        destinations.set_base(settings[n], bases[n].load(std::memory_order_relaxed));
    }
}

void EffectNode::read_settings(const DestinationValues& destinations) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < settings.size(); ++n) {
        values[n] = destinations.at(settings[n]);
    }
}

void EffectNode::run(const ModulationTime& time, double* left, double* right,
                     std::size_t frames) noexcept EVENFLOW_REALTIME
{
    playing.effect->process(values, time, left, right, frames);
    const bool broken = !all_finite(left, frames) || !all_finite(right, frames);
    if (broken) {
        std::fill_n(left, frames, 0.0);
        std::fill_n(right, frames, 0.0);
        playing.effect->reset();
        playing.untold = playing.untold || !playing.broken;
    }
    playing.broken = broken;
}

void EffectNode::process(const DestinationValues& destinations, const ModulationTime& time,
                         double* left, double* right, std::size_t frames,
                         std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    GainRamp& on = playing.on;
    on.set_target(enabled ? 1.0 : 0.0, fade_frames);
    if (rests()) {
        return;
    }
    const auto silent = [frames](const double* side) noexcept EVENFLOW_REALTIME {
        return std::all_of(side, side + frames, [](double sample) { return sample == 0.0; });
    };
    if (!rings() && silent(left) && silent(right)) {
        skip(destinations, time, frames, fade_frames);
        return;
    }
    read_settings(destinations);
    if (on.settled()) {
        run(time, left, right, frames);
        return;
    }
    std::copy_n(left, frames, dry_left.data());
    std::copy_n(right, frames, dry_right.data());
    run(time, left, right, frames);
    for (std::size_t n = 0; n < frames; ++n) {
        const double share = on.next();
        left[n] = dry_left[n] + share * (left[n] - dry_left[n]);
        right[n] = dry_right[n] + share * (right[n] - dry_right[n]);
    }
}

void EffectNode::skip(const DestinationValues& destinations, const ModulationTime& time,
                      std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    playing.on.set_target(enabled ? 1.0 : 0.0, fade_frames);
    if (rests()) {
        return;
    }
    read_settings(destinations);
    playing.effect->skip(values, time, frames);
    playing.broken = false;
    playing.on.advance(frames);
}

bool EffectNode::rings() const noexcept EVENFLOW_REALTIME
{
    return !rests() && playing.effect->rings();
}

void EffectNode::take_over_from(EffectNode& old) noexcept EVENFLOW_REALTIME
{
    // One made for another device rate begins anew.
    if (old.sample_rate == sample_rate) {
        std::swap(playing, old.playing);
    }
}

} // namespace evenflow::engine
