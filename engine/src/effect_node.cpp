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
        settings.push_back(table[n].modulated
                               ? destinations.add(EffectSettingDestination{device.id, n},
                                                  table[n].range())
                               : no_destination);
    }
    playing.effect = make_built_in_effect(device.effect, device_rate, device.values);
    latency_ = playing.effect->latency();
    bypass.prepare(latency_);
    if (playing.effect->reading()) {
        readings_ = std::make_unique<PublishedEffectReading>();
    }
    for (std::size_t n = 0; n < table.size(); ++n) {
        bases[n].store(table[n].base_of(device.values[n]), std::memory_order_relaxed);
    }
}

void EffectNode::set(const EffectDevice& device) noexcept
{
    const std::span<const EffectSetting> table = type->settings;
    for (std::size_t n = 0; n < bases.size(); ++n) {
        // One that is not a Destination is what the graph was made for (FX-7): the
        // next graph has the new value.
        if (settings[n] != no_destination) {
            bases[n].store(table[n].base_of(device.values[n]), std::memory_order_relaxed);
        }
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
        if (settings[n] != no_destination) {
            destinations.set_base(settings[n], bases[n].load(std::memory_order_relaxed));
        }
    }
}

void EffectNode::read_settings(const DestinationValues& destinations) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < settings.size(); ++n) {
        if (settings[n] != no_destination) {
            values[n] = destinations.at(settings[n]);
        } else {
            values[n] = DestinationBlock{};
            values[n].value = bases[n].load(std::memory_order_relaxed);
        }
    }
}

void EffectNode::run(double* left, double* right,
                     std::size_t frames) noexcept EVENFLOW_REALTIME
{
    playing.effect->process(values, left, right, frames);
    const bool broken = !all_finite(left, frames) || !all_finite(right, frames);
    if (broken) {
        std::fill_n(left, frames, 0.0);
        std::fill_n(right, frames, 0.0);
        playing.effect->reset();
        playing.untold = playing.untold || !playing.broken;
    }
    playing.broken = broken;
}

void EffectNode::process(const DestinationValues& destinations, double* left, double* right,
                         std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    GainRamp& on = playing.on;
    on.set_target(enabled ? 1.0 : 0.0, fade_frames);
    const bool has_latency = !bypass.passes_through();
    if (rests()) {
        if (!has_latency) {
            return;
        }
        // Off, but it still delays its input by its latency (TRK-3, FX-7).
        bypass.process({left, right}, frames, fade_frames);
        return;
    }
    const auto silent = [frames](const double* side) noexcept EVENFLOW_REALTIME {
        return std::all_of(side, side + frames, [](double sample) { return sample == 0.0; });
    };
    if (!rings() && silent(left) && silent(right)) {
        skip(destinations, frames, fade_frames);
        return;
    }
    read_settings(destinations);
    const bool fading = !on.settled();
    if (has_latency || fading) {
        std::copy_n(left, frames, dry_left.data());
        std::copy_n(right, frames, dry_right.data());
        if (has_latency) {
            bypass.process({dry_left.data(), dry_right.data()}, frames, fade_frames);
        }
    }
    run(left, right, frames);
    publish_reading();
    if (!fading) {
        return; // the pass-through was fed above, ready for when it is switched off
    }
    for (std::size_t n = 0; n < frames; ++n) {
        const double share = on.next();
        left[n] = dry_left[n] + share * (left[n] - dry_left[n]);
        right[n] = dry_right[n] + share * (right[n] - dry_right[n]);
    }
}

void EffectNode::skip(const DestinationValues& destinations, std::size_t frames,
                      std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    playing.on.set_target(enabled ? 1.0 : 0.0, fade_frames);
    const bool has_latency = !bypass.passes_through();
    if (rests()) {
        if (has_latency) {
            bypass.skip(frames);
        }
        return;
    }
    read_settings(destinations);
    if (has_latency) {
        bypass.skip(frames);
    }
    playing.effect->skip(values, frames);
    publish_reading();
    playing.broken = false;
    playing.on.advance(frames);
}

bool EffectNode::rings() const noexcept EVENFLOW_REALTIME
{
    if (!bypass.drained()) {
        return true;
    }
    return !rests() && playing.effect->rings();
}

void EffectNode::take_over_from(EffectNode& old) noexcept EVENFLOW_REALTIME
{
    // One made for another device rate begins anew.
    if (old.sample_rate != sample_rate) {
        return;
    }
    bypass.take_over_from(old.bypass);
    std::swap(playing, old.playing);
    // What nobody has read yet.
    if (readings_ && old.readings_) {
        const EffectReading unread = old.readings_->read();
        readings_->publish(unread.input_db, unread.reduction_db);
    }
}

} // namespace evenflow::engine
