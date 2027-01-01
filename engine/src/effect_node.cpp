// SPDX-License-Identifier: AGPL-3.0-or-later

#include "effect_node.hpp"

#include "finite.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {

namespace {

// How long a delay or a reverb's input takes to close or open when it is
// switched off or on (FX-6).
constexpr double ringing_fade_seconds = 0.01;

void raise(std::atomic<double>& held, double value) noexcept EVENFLOW_REALTIME
{
    if (value > held.load(std::memory_order_relaxed)) {
        held.store(value, std::memory_order_relaxed);
    }
}

} // namespace

EffectNode::EffectNode(const EffectDevice& device, double device_rate,
                       DestinationValues& destinations, const HardwareLink& link)
    : id(device.id),
      type(&effect_type(device.effect)),
      enabled(device.enabled),
      sample_rate(device_rate),
      bases(device.values.size()),
      values(device.values.size()),
      hardware_input(link.input)
{
    const std::span<const EffectSetting> table = type->settings;
    for (std::size_t n = 0; n < table.size(); ++n) {
        settings.push_back(table[n].modulated
                               ? destinations.add(EffectSettingDestination{device.id, n},
                                                  table[n].range())
                               : no_destination);
    }
    playing.effect = make_built_in_effect(
        device.effect, device_rate, static_cast<std::uint64_t>(device.id), device.values);
    if (type->hardware) {
        gear = std::make_unique<PublishedGearLevels>();
    }
    if (type->hardware && !type->instrument && link.input && link.output) {
        send = std::make_unique<HardwareSend>();
        send->to = *link.output;
    }
    latency_ = type->hardware ? link.latency : playing.effect->latency();
    fills_in_ = playing.effect->fills_in();
    bypass.prepare(latency_);
    if (playing.effect->reading()) {
        readings_ = std::make_unique<PublishedEffectReading>();
    }
    if (type->sidechain) {
        side = std::make_unique<SideInput>();
        side->delay.prepare(latency_);
        has_source = device.sidechain.source.has_value();
    }
    if (device.effect == EffectKind::parametric_eq) {
        input_ = std::make_unique<RecentSound>();
        output_ = std::make_unique<RecentSound>();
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
        open.assign(frames, 0.0);
    }
    if (send && send->left.size() < frames) {
        send->left.assign(frames, 0.0);
        send->right.assign(frames, 0.0);
    }
    if (side && side->left.size() < frames) {
        side->left.assign(frames, 0.0);
        side->right.assign(frames, 0.0);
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
        if (settings[n] == no_destination) {
            values[n] = {.value = bases[n].load(std::memory_order_relaxed)};
        } else if (!enabled && type->settings[n].ends_when_off) {
            values[n] = {.value = type->settings[n].initial};
        } else {
            values[n] = destinations.at(settings[n]);
        }
    }
    playing.effect->switched(enabled);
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

void EffectNode::run_ringing(const ModulationTime& time, double* left, double* right,
                             std::size_t frames) noexcept EVENFLOW_REALTIME
{
    // Fully on: the effect hears the sound and puts out what it makes of it,
    // Mix included, as any other effect does.
    if (playing.on.settled() && playing.on.value() == 1.0) {
        run(time, left, right, frames);
        return;
    }
    std::copy_n(left, frames, dry_left.data());
    std::copy_n(right, frames, dry_right.data());
    GainRamp& on = playing.on;
    for (std::size_t n = 0; n < frames; ++n) {
        const double share = on.next();
        open[n] = share;
        left[n] = dry_left[n] * share;
        right[n] = dry_right[n] * share;
    }
    playing.effect->process(values, time, left, right, frames);
    const bool broken = !all_finite(left, frames) || !all_finite(right, frames);
    if (broken) {
        std::fill_n(left, frames, 0.0);
        std::fill_n(right, frames, 0.0);
        playing.effect->reset();
        playing.untold = playing.untold || !playing.broken;
        playing.broken = true;
        return;
    }
    playing.broken = false;
    // What the effect puts out, added to the dry signal as the input closes
    // (FX-6): the dry part goes from what Mix left to the whole input.
    for (std::size_t n = 0; n < frames; ++n) {
        const double dry_part = 1.0 - open[n];
        left[n] += dry_part * dry_left[n];
        right[n] += dry_part * dry_right[n];
    }
}

std::size_t EffectNode::switching_frames(std::size_t fade_frames) const noexcept EVENFLOW_REALTIME
{
    if (!type->rings_out) {
        return fade_frames;
    }
    return std::max<std::size_t>(
        1, static_cast<std::size_t>(std::lround(sample_rate * ringing_fade_seconds)));
}

void EffectNode::aim_switch(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    GainRamp& on = playing.on;
    if (!is_on()) {
        playing.fills = 0;
    } else if (!type->rings_out && !type->hardware && playing.fills == 0 && on.settled()
               && on.value() == 0.0 && !playing.was_on) {
        playing.fills = fills_in_;
        if (playing.fills != 0) {
            playing.effect->reset(); // what it heard before it was switched off is long gone
        }
    }
    playing.was_on = is_on();
    on.set_target(is_on() && playing.fills == 0 ? 1.0 : 0.0, switching_frames(fade_frames));
}

bool EffectNode::side_sounds(std::size_t frames) const noexcept EVENFLOW_REALTIME
{
    if (!side) {
        return false;
    }
    const auto sounds = [frames](const std::vector<double>& buffer) noexcept EVENFLOW_REALTIME {
        return std::any_of(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(frames),
                           [](double sample) { return sample != 0.0; });
    };
    return !(side->listening.settled() && side->listening.value() == 0.0)
           || (has_source && (sounds(side->left) || sounds(side->right)));
}

void EffectNode::listen_to_side(double* left, double* right, std::size_t frames,
                                std::size_t fade_frames, bool listened) noexcept EVENFLOW_REALTIME
{
    if (!side) {
        return;
    }
    // As late as what comes out (FX-7).
    side->delay.process({side->left.data(), side->right.data()}, frames, fade_frames);
    GainRamp& listening = side->listening;
    listening.set_target(listened && has_source ? 1.0 : 0.0, fade_frames);
    if (listening.settled() && listening.value() == 0.0) {
        return;
    }
    for (std::size_t n = 0; n < frames; ++n) {
        const double part = listening.next();
        left[n] += part * (side->left[n] - left[n]);
        right[n] += part * (side->right[n] - right[n]);
    }
}

void EffectNode::process(const DestinationValues& destinations, const ModulationTime& time,
                         double* left, double* right, std::size_t frames, std::size_t fade_frames,
                         bool listened, const DeviceInputs& inputs) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    double came_in = 0.0;
    if (type->hardware) {
        // One that fades out, since its output went, sends into nothing.
        playing.effect->hear_hardware(
            {.inputs = &inputs,
             .from = &hardware_input,
             .send_left = send ? send->left.data() : open.data(),
             .send_right = send ? send->right.data() : open.data(),
             .dry_left = dry_left.data(),
             .dry_right = dry_right.data(),
             .came_in = &came_in});
    }
    aim_switch(fade_frames);
    GainRamp& on = playing.on;
    const bool has_latency = !bypass.passes_through();
    if (rests() && playing.fills == 0) {
        // Off, but it still delays its input by its latency (TRK-3, FX-7).
        if (has_latency) {
            bypass.process({left, right}, frames, fade_frames);
        }
        // Listen plays what reaches it, as it does not listen (SIDE-4).
        listen_to_side(left, right, frames, fade_frames, listened);
        return;
    }
    const auto silent = [frames](const double* channel) noexcept EVENFLOW_REALTIME {
        return std::all_of(channel, channel + frames, [](double sample) { return sample == 0.0; });
    };
    if (!rings() && silent(left) && silent(right) && !side_sounds(frames)) {
        skip(destinations, time, frames, fade_frames);
        return;
    }
    read_settings(destinations);
    if (side) {
        playing.effect->hear_sidechain(side->left.data(), side->right.data(), has_source);
    }
    if (input_) {
        input_->write(left, right, frames);
    }
    if (type->rings_out) {
        // It has no latency: nothing that rings out when it is off does.
        run_ringing(time, left, right, frames);
        return;
    }
    const bool fading = !on.settled() || playing.fills != 0;
    if (has_latency || fading || type->hardware) {
        std::copy_n(left, frames, dry_left.data());
        std::copy_n(right, frames, dry_right.data());
        if (has_latency) {
            bypass.process({dry_left.data(), dry_right.data()}, frames, fade_frames);
        }
    }
    run(time, left, right, frames);
    if (send) {
        send->sounds = !playing.broken;
    }
    if (gear) {
        raise(gear->in, came_in);
    }
    publish_reading();
    if (fading) {
        playing.fills -= std::min(playing.fills, frames);
        for (std::size_t n = 0; n < frames; ++n) {
            const double share = on.next();
            if (send) {
                send->left[n] *= share;
                send->right[n] *= share;
            }
            left[n] = dry_left[n] + share * (left[n] - dry_left[n]);
            right[n] = dry_right[n] + share * (right[n] - dry_right[n]);
        }
    }
    if (send && send->sounds) {
        for (std::size_t n = 0; n < frames; ++n) {
            raise(gear->out, std::max(std::abs(send->left[n]), std::abs(send->right[n])));
        }
    }
    // Otherwise the pass-through was fed above, ready for when it is switched off.
    listen_to_side(left, right, frames, fade_frames, listened);
    if (output_) {
        output_->write(left, right, frames);
    }
}

void EffectNode::skip(const DestinationValues& destinations, const ModulationTime& time,
                      std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    aim_switch(fade_frames);
    playing.fills = 0; // silence is all there is to fill it with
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
    if (side) {
        if (!side->delay.passes_through()) {
            side->delay.skip(frames);
        }
        side->listening.advance(frames);
        playing.effect->hear_sidechain(side->left.data(), side->right.data(), has_source);
    }
    playing.effect->skip(values, time, frames);
    publish_reading();
    playing.broken = false;
    playing.on.advance(frames);
}

bool EffectNode::rings() const noexcept EVENFLOW_REALTIME
{
    if (!bypass.drained() || (side && !side->delay.drained())) {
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
    if (side && old.side) {
        side->listening = old.side->listening;
        side->delay.take_over_from(old.side->delay);
    }
    // What nobody has read yet.
    if (readings_ && old.readings_) {
        const EffectReading unread = old.readings_->read();
        readings_->publish(unread.input_db, unread.reduction_db);
    }
    if (input_ && old.input_) {
        input_->take_over_from(*old.input_);
        output_->take_over_from(*old.output_);
    }
}

} // namespace evenflow::engine
