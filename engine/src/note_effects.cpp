// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_effects.hpp"

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::engine {

void NoteEffects::add(const EffectDevice& device, DestinationValues& destinations)
{
    const EffectType& type = effect_type(device.effect);
    Each each{.id = device.id,
              .type = &type,
              .enabled = device.enabled,
              .settings = {},
              .bases = std::vector<std::atomic<double>>(device.values.size()),
              .values = device.values,
              .effect = make_note_effect(device.effect),
              .out = std::make_unique<NoteWriter>()};
    each.out->prepare();
    for (std::size_t n = 0; n < type.settings.size(); ++n) {
        const EffectSetting& setting = type.settings[n];
        each.settings.push_back(setting.modulated
                                    ? destinations.add(EffectSettingDestination{device.id, n},
                                                       setting.range())
                                    : no_destination);
        each.bases[n].store(setting.base_of(device.values[n]), std::memory_order_relaxed);
    }
    if (effects_.empty()) {
        in_.prepare();
    }
    effects_.push_back(std::move(each));
}

void NoteEffects::set(const EffectDevice& device) noexcept
{
    const auto found = std::ranges::find(effects_, device.id, &Each::id);
    if (found == effects_.end()) {
        return;
    }
    for (std::size_t n = 0; n < found->bases.size(); ++n) {
        found->bases[n].store(found->type->settings[n].base_of(device.values[n]),
                              std::memory_order_relaxed);
    }
}

std::optional<MidiEffectNotes> NoteEffects::seen(DeviceId device) noexcept
{
    const auto found = std::ranges::find(effects_, device, &Each::id);
    if (found == effects_.end()) {
        return std::nullopt;
    }
    const std::int32_t step = found->step->load(std::memory_order_relaxed);
    return MidiEffectNotes{.in = found->seen_in->take(),
                           .out = found->seen_out->take(),
                           .step = step >= 0 ? std::optional(static_cast<std::size_t>(step))
                                             : std::nullopt};
}

void NoteEffects::set_bases(DestinationValues& destinations) const noexcept EVENFLOW_REALTIME
{
    for (const Each& each : effects_) {
        for (std::size_t n = 0; n < each.settings.size(); ++n) {
            if (each.settings[n] != no_destination) {
                destinations.set_base(each.settings[n],
                                      each.bases[n].load(std::memory_order_relaxed));
            }
        }
    }
}

void NoteEffects::read_settings(const DestinationValues& destinations) noexcept EVENFLOW_REALTIME
{
    for (Each& each : effects_) {
        for (std::size_t n = 0; n < each.settings.size(); ++n) {
            const std::size_t place = each.settings[n];
            each.values[n] = place == no_destination || destinations.unmodulated(place)
                                 ? each.bases[n].load(std::memory_order_relaxed)
                                 : destinations.last(place);
        }
    }
}

void NoteEffects::take_over_from(NoteEffects& old) noexcept EVENFLOW_REALTIME
{
    held_ = old.held_;
    const bool same = std::ranges::equal(
        effects_, old.effects_, [](const Each& now, const Each& before) noexcept EVENFLOW_REALTIME {
            return now.id == before.id && now.type == before.type && now.enabled == before.enabled;
        });
    anew_ = !same || old.anew_;
    if (!same) {
        return;
    }
    for (std::size_t n = 0; n < effects_.size(); ++n) {
        std::swap(effects_[n].effect, old.effects_[n].effect);
        std::swap(effects_[n].seen_in, old.effects_[n].seen_in);
        std::swap(effects_[n].seen_out, old.effects_[n].seen_out);
        effects_[n].out->take_over_from(*old.effects_[n].out);
    }
}

void NoteEffects::clear() noexcept EVENFLOW_REALTIME
{
    held_ = {};
    for (Each& each : effects_) {
        each.effect->reset();
        each.out->forget();
        each.seen_in->clear();
        each.seen_out->clear();
        each.step->store(-1, std::memory_order_relaxed);
    }
}

std::span<const LiveMidiEvent> NoteEffects::run(std::span<const LiveMidiEvent> in,
                                                const NoteTime& time) noexcept EVENFLOW_REALTIME
{
    in_.begin_block();
    if (std::exchange(anew_, false)) {
        for (Each& each : effects_) {
            each.effect->reset();
            each.out->forget();
            each.seen_in->clear();
            each.seen_out->clear();
        }
        for (std::size_t pitch = 0; pitch < held_.size(); ++pitch) {
            if (const Held& held = held_[pitch]; held.velocity != 0) {
                in_.note_on(static_cast<std::uint8_t>(pitch), held.velocity, 0,
                            {.tune = held.tune});
                held.expression.tell(static_cast<std::uint8_t>(pitch),
                                     [this](const MidiMessage& message) noexcept
                                     EVENFLOW_REALTIME { in_.control(message, 0); });
            }
        }
    }
    for (const LiveMidiEvent& event : in) {
        if (!event.message.is_note()) {
            if (event.message.is_note_expression()) {
                held_[event.message.data1].expression.take(event.message.note_expression());
            }
            in_.control(event.message, event.frame);
            continue;
        }
        const std::uint8_t pitch = event.message.data1;
        Held& held = held_[pitch];
        if (held.velocity != 0) {
            in_.note_off(pitch, event.frame, release_of(event));
            held = {};
        }
        if (starts_note(event) && in_.has_room()) {
            held = {.velocity = event.message.data2, .tune = event.tune, .ticks = event.ticks};
            in_.note_on(pitch, held.velocity, event.frame, {.tune = held.tune}, held.ticks);
        }
    }
    std::span<const LiveMidiEvent> notes = in_.events();
    for (Each& each : effects_) {
        each.out->begin_block();
        if (each.enabled) {
            each.seen_in->follow(notes);
            each.effect->process(notes, time, each.values, *each.out);
            notes = each.out->events();
            each.seen_out->follow(notes);
            const auto step = each.effect->step();
            each.step->store(step ? static_cast<std::int32_t>(*step) : -1,
                             std::memory_order_relaxed);
        }
    }
    return notes;
}

} // namespace evenflow::engine
