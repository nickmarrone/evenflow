// SPDX-License-Identifier: AGPL-3.0-or-later

#include "chain.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace evenflow::engine {

void Chain::add(const PluginDevice& device, ResolvedPlugin resolved,
                const std::vector<ModulationAmount>& amounts, DestinationValues& destinations)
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
            plugin.hosted->parameters().add_destinations(device.id, amounts, destinations);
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
}

void Chain::add(const EffectDevice& device, double sample_rate, DestinationValues& destinations)
{
    entries_.emplace_back(std::in_place_type<EffectNode>, device, sample_rate, destinations);
}

void Chain::take(PluginOutput output)
{
    if (output.number == 0 || output.number > Sandbox::further_outputs || takes(output)) {
        return;
    }
    for (Entry& entry : entries_) {
        auto* const plugin = std::get_if<Plugin>(&entry);
        if (plugin != nullptr && plugin->id == output.device) {
            const auto after =
                std::ranges::upper_bound(plugin->further, output.number, {}, &Further::number);
            plugin->further.insert(after, Further{.number = output.number, .left = {}, .right = {}});
            plugin->wanted |= 1u << (output.number - 1);
        }
    }
}

bool Chain::has_instrument() const noexcept
{
    return std::any_of(entries_.begin(), entries_.end(), [](const Entry& entry) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        return plugin != nullptr && plugin->is_instrument;
    });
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
        }
    }
    return frames;
}

std::size_t Chain::reported_dry_latency() const noexcept
{
    std::size_t frames = 0;
    for (const Entry& entry : entries_) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        frames += plugin != nullptr && plugin->is_instrument ? plugin->latency : 0;
    }
    return frames;
}

std::size_t Chain::running_dry_latency() const noexcept
{
    std::size_t frames = 0;
    for (const Entry& entry : entries_) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        frames += plugin != nullptr && plugin->is_instrument && plugin->runs() ? plugin->latency
                                                                               : 0;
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
        }
    }
    return frames;
}

void Chain::set_lateness(DestinationValues& destinations, std::size_t late) const
{
    for (const Entry& entry : entries_) {
        if (const auto* const effect = std::get_if<EffectNode>(&entry)) {
            for (const std::size_t setting : effect->settings) {
                if (setting != EffectNode::no_destination) {
                    destinations.set_lateness(setting, late);
                }
            }
            late += effect->latency();
        } else if (const auto* const plugin = std::get_if<Plugin>(&entry)) {
            for (const PluginParameters::Modulated& parameter : plugin->modulated) {
                destinations.set_lateness(parameter.destination, late);
            }
            late += plugin->runs() ? plugin->latency : 0;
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
        }
    }
}

void Chain::set(const Track& track) noexcept
{
    for (Entry& entry : entries_) {
        if (auto* const effect = std::get_if<EffectNode>(&entry)) {
            if (const auto* const device = track.device<EffectDevice>(effect->id)) {
                effect->set(*device);
            }
        }
    }
}

const EffectType* Chain::effect_type_of(DeviceId device) const noexcept
{
    for (const Entry& entry : entries_) {
        const auto* const effect = std::get_if<EffectNode>(&entry);
        if (effect != nullptr && effect->id == device) {
            return effect->type;
        }
    }
    return nullptr;
}

std::optional<EffectReading> Chain::take_reading(DeviceId device) noexcept
{
    EffectNode* const effect = effect_node(device);
    return effect != nullptr ? effect->take_reading() : std::nullopt;
}

EffectNode* Chain::effect_node(DeviceId device) noexcept
{
    for (Entry& entry : entries_) {
        auto* const effect = std::get_if<EffectNode>(&entry);
        if (effect != nullptr && effect->id == device) {
            return effect;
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
        }
    }
    return std::nullopt;
}

void Chain::reset() noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        if (auto* const effect = std::get_if<EffectNode>(&entry)) {
            effect->reset();
        } else if (auto* const plugin = std::get_if<Plugin>(&entry);
                   plugin != nullptr && plugin->hosted != nullptr) {
            plugin->hosted->reset();
            if (plugin->side != nullptr) {
                plugin->side->delay.clear();
            }
        }
    }
}

SideInput* Chain::side_of(Entry& entry) noexcept EVENFLOW_REALTIME
{
    if (auto* const plugin = std::get_if<Plugin>(&entry)) {
        return plugin->side.get();
    }
    return std::get<EffectNode>(entry).side.get();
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
    }
    return {};
}

void Chain::clear_sides(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    for (Entry& entry : entries_) {
        if (SideInput* const input = side_of(entry)) {
            std::fill_n(input->left.data(), frames, 0.0);
            std::fill_n(input->right.data(), frames, 0.0);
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
        }
    }
}

bool Chain::needs_rounds() const noexcept EVENFLOW_REALTIME
{
    return live_ && std::any_of(entries_.begin(), entries_.end(), [](const Entry& entry) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        return plugin != nullptr && !plugin->skipped();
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
        if (plugin != nullptr && plugin->runs()) {
            break;
        }
    }
    return from;
}

void Chain::run_effects_to(std::size_t end) noexcept EVENFLOW_REALTIME
{
    for (; place_ < end; ++place_) {
        if (auto* const effect = std::get_if<EffectNode>(&entries_[place_])) {
            effect->process(*block_.values, block_.time, block_.left, block_.right,
                            block_.frames, block_.fade_frames, block_.listened == effect->id);
        }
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
    instrument_ = nullptr;
    for (Entry& entry : entries_) {
        auto* const plugin = std::get_if<Plugin>(&entry);
        if (plugin == nullptr || !plugin->sent_to) {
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
            for (Further& output : plugin->further) {
                output.played = false;
            }
        }
    }
}

bool Chain::takes(PluginOutput output) const noexcept EVENFLOW_REALTIME
{
    return std::any_of(entries_.begin(), entries_.end(), [output](const Entry& entry) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        return plugin != nullptr && plugin->id == output.device
               && std::ranges::find(plugin->further, output.number, &Further::number)
                      != plugin->further.end();
    });
}

Chain::Sound Chain::further_output(PluginOutput output) const noexcept EVENFLOW_REALTIME
{
    for (const Entry& entry : entries_) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        if (plugin == nullptr || plugin->id != output.device) {
            continue;
        }
        for (const Further& each : plugin->further) {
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
    if (notes_ != nullptr && tail_ == nullptr) {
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
    const auto first = std::find_if(entries_.begin(), entries_.end(), [](const Entry& entry) {
        const auto* const plugin = std::get_if<Plugin>(&entry);
        return plugin != nullptr && !plugin->skipped();
    });
    run_effects_to(static_cast<std::size_t>(first - entries_.begin()));
    if (has_missing()) {
        fall_silent();
    }
}

bool Chain::send_next(BlockSandboxes& sandboxes) noexcept EVENFLOW_REALTIME
{
    in_ = nullptr;
    take_sides();
    if (state_ != State::playing) {
        return false;
    }
    const std::size_t head = next_running(place_);
    if (head == entries_.size()) {
        return false;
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
                         static_cast<std::uint32_t>(frames));
        }
        hosted.parameters().send(*sandbox, slot, plugin->modulated, values, frames);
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
    return next_running(place_) != entries_.size();
}

void Chain::late(const Sandbox& sandbox) noexcept EVENFLOW_REALTIME
{
    if (in_ == &sandbox) {
        instrument_ = nullptr;
        for (Entry& entry : entries_) {
            if (auto* const plugin = std::get_if<Plugin>(&entry)) {
                plugin->sent_to = std::nullopt;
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
    run_effects_to(entries_.size());
    state_ = State::idle;
    in_ = nullptr;
}

bool Chain::rings() const noexcept EVENFLOW_REALTIME
{
    return std::any_of(entries_.begin(), entries_.end(), [](const Entry& entry) {
        const auto* const effect = std::get_if<EffectNode>(&entry);
        return effect != nullptr && effect->rings();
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
        }
    }
}

bool Chain::take_over_from(Chain& old) noexcept EVENFLOW_REALTIME
{
    bool shared = false;
    for (Entry& entry : entries_) {
        auto* const plugin = std::get_if<Plugin>(&entry);
        for (const Entry& other : old.entries_) {
            const auto* const before = std::get_if<Plugin>(&other);
            if (plugin == nullptr || before == nullptr) {
                continue;
            }
            if (before->id == plugin->id) {
                plugin->reported = before->reported;
                if (plugin->side != nullptr && before->side != nullptr) {
                    plugin->side->listening = before->side->listening;
                    plugin->side->delay.take_over_from(before->side->delay);
                }
            }
            shared = shared || (plugin->hosted != nullptr && plugin->hosted == before->hosted);
            if (plugin->is_instrument && before->is_instrument && notes_ != nullptr
                && old.notes_ != nullptr && plugin->hosted == before->hosted) {
                *notes_ = *old.notes_;
            }
        }
    }
    if (old.notes_ != nullptr && !shared) {
        return false;
    }
    old.live_ = false;
    for (Entry& entry : entries_) {
        auto* const effect = std::get_if<EffectNode>(&entry);
        if (effect == nullptr) {
            continue;
        }
        const auto is_it = [effect](const Entry& other) noexcept EVENFLOW_REALTIME {
            const auto* const found = std::get_if<EffectNode>(&other);
            return found != nullptr && found->id == effect->id;
        };
        const auto before = std::find_if(old.entries_.begin(), old.entries_.end(), is_it);
        if (before != old.entries_.end()) {
            effect->take_over_from(*std::get_if<EffectNode>(&*before));
        } else {
            effect->come_in();
        }
    }
    return true;
}

} // namespace evenflow::engine
