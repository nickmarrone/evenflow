// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/controllers.hpp>

#include "controller_tables.hpp"
#include "live_midi.hpp"
#include "render_graph.hpp"
#include "scene_player.hpp"

#include <evenflow/engine/recorder.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {
namespace {

bool is_driven(const Project& project, const ModulationDestination& destination)
{
    return project.lane(destination) != nullptr || project.amounts_to(destination).range
           || project.has_clip_automation(destination);
}

} // namespace

void Controllers::take_over(const ModulationDestination& destination, double value)
{
    if (std::isnan(value)) { // a volume may be at minus infinity
        return;
    }
    const auto held = std::ranges::find(held_, destination, &HeldControl::destination);
    if (held != held_.end()) {
        held->value = value;
        send_hand(*held, true);
        return;
    }
    const bool alone = project_ && !is_driven(*project_, destination);
    held_.push_back({.destination = destination, .value = value, .alone = alone});
    if (alone) {
        compile_again_(); // with a place for the hand
    }
    send_hand(held_.back(), true);
}

void Controllers::release(const ModulationDestination& destination)
{
    const auto held = std::ranges::find(held_, destination, &HeldControl::destination);
    if (held != held_.end()) {
        const HeldControl control = *held;
        held_.erase(held);
        send_hand(control, false);
    }
}

void Controllers::release_all()
{
    while (!held_.empty()) {
        release(ModulationDestination{held_.back().destination});
    }
}

const HeldControl* Controllers::held(const ModulationDestination& destination) const noexcept
{
    const auto held = std::ranges::find(held_, destination, &HeldControl::destination);
    return held != held_.end() ? &*held : nullptr;
}

void Controllers::let_go_of_gone(const Project& project)
{
    for (HeldControl& control : held_) {
        control.alone = control.alone && !is_driven(project, control.destination);
    }
    std::erase_if(held_, [&](const HeldControl& control) {
        return control.alone ? !project.has(control.destination)
                             : !is_driven(project, control.destination);
    });
}

void Controllers::send_hand(const HeldControl& control, bool holds)
{
    const auto waits = std::ranges::find_if(unsent_hands_, [&](const HandMove& move) {
        return move.control.destination == control.destination;
    });
    if (waits != unsent_hands_.end()) {
        *waits = {.control = control, .holds = holds};
    } else {
        unsent_hands_.push_back({.control = control, .holds = holds});
    }
    send_hands();
}

void Controllers::send_hands()
{
    std::size_t sent = 0;
    while (sent < unsent_hands_.size() && hands_.try_push(unsent_hands_[sent])) {
        ++sent;
    }
    unsent_hands_.erase(unsent_hands_.begin(),
                        unsent_hands_.begin() + static_cast<std::ptrdiff_t>(sent));
}

void Controllers::apply_hands(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    const auto glide = static_cast<std::size_t>(release_seconds * rate_);
    while (const auto move = hands_.try_pop()) {
        const HeldControl& control = move->control;
        if (move->unless_after != 0) {
            RenderGraph* const current = graphs_.playing();
            const bool moved_on =
                current != nullptr && current->controllers().last_move(current->place_of(control.destination))
                       > move->unless_after;
            if (moved_on) {
                continue;
            }
        } else {
            recorder_.tell_hand(control, move->holds, block);
        }
        // In the graphs that fade out too.
        graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
            if (move->holds) {
                graph.take_over(control.destination, control.value);
            } else {
                graph.release(control.destination, glide);
            }
        });
    }
}

void Controllers::apply(const TransportBlock& block, std::uint32_t frames, LiveMidi& midi) noexcept
    EVENFLOW_REALTIME
{
    RenderGraph* const current = graphs_.playing();
    if (current == nullptr || current->controllers().empty()) {
        return;
    }
    ControllerTables& tables = current->controllers();
    const std::span<ControllerNode> nodes = tables.controllers_;
    const std::span<const TriggerNode> triggers = tables.triggers_;
    std::vector<std::size_t>& busy = tables.busy_;
    for (const std::size_t n : busy) {
        ControllerNode& node = nodes[n];
        if (const auto late = node.reader.wait(frames / rate_)) {
            turn(*current, node, *late, 0, 0, block);
        }
    }
    midi.take_out([&](const LiveMidiEvent& event) noexcept EVENFLOW_REALTIME {
        bool mapped = false;
        bool passes_on = false;
        for (const TriggerNode& node : triggers) {
            if (node.port == event.port && node.trigger.pressed(event.message)) {
                mapped = true;
                passes_on = passes_on || node.passes_on;
            }
        }
        for (const PadNode& node : tables.pads_) {
            if (node.port == event.port && node.mapping.hit(event.message)) {
                mapped = true;
                passes_on = passes_on || node.mapping.passes_on;
            }
        }
        for (const std::size_t n : tables.hearing(event.message)) {
            ControllerNode& node = nodes[n];
            if (node.port != event.port) {
                continue;
            }
            const ControlReader::Heard heard =
                node.reader.hear(node.mapping.control, event.message);
            if (heard.mine) {
                node.quiet = 0.0;
                if (!std::exchange(node.busy, true)) {
                    busy.push_back(n); // there is room
                }
                node.heard = node.mapping.steps ? std::nullopt : heard.position;
            }
            mapped = mapped || heard.mine;
            passes_on = passes_on || (heard.mine && node.mapping.passes_on);
            if (heard.position) {
                const int steps =
                    node.mapping.steps ? steps_of(*node.mapping.steps, event.message.data2) : 0;
                turn(*current, node, *heard.position, steps, event.frame, block);
            }
        }
        return mapped && !passes_on;
    });
    for (const std::size_t n : busy) {
        ControllerNode& node = nodes[n];
        if (!node.told || !node.wait_told) { // what finds no room is told in the next block
            const bool told = moves_.try_push(
                {.move = {.destination = node.mapping.destination, .value = node.value},
                 .number = node.told ? 0 : node.number,
                 .layered = node.layered,
                 .mapping = node.mapping.id,
                 .waits_at = node.waits_at});
            node.told = node.told || told;
            node.wait_told = node.wait_told || told;
        }
    }
    const std::span<ControllerPlace> places = tables.places_;
    const auto show = [&](std::size_t n) noexcept EVENFLOW_REALTIME {
        ControllerNode& node = nodes[n];
        const std::optional<double> stands = current->stands_at(node.place);
        const double way = node.to - node.from;
        places[n].stands.store(stands && way != 0.0
                                   ? std::clamp((*stands - node.from) / way, 0.0, 1.0)
                                   : -1.0,
                               std::memory_order_relaxed);
        places[n].heard.store(node.heard.value_or(-1.0), std::memory_order_relaxed);
        places[n].moves.store(node.quiet < quiet_seconds, std::memory_order_relaxed);
    };
    for (const std::size_t n : busy) {
        show(n);
        ControllerNode& node = nodes[n];
        node.quiet += frames / rate_;
        // Until it has been shown not to move.
        node.busy = node.quiet - frames / rate_ < quiet_seconds || !node.told
                    || !node.wait_told || node.reader.waits();
    }
    std::erase_if(busy, [&](std::size_t n) noexcept EVENFLOW_REALTIME { return !nodes[n].busy; });
    // What the calm ones move may be moved by something else: a part of them in each block.
    constexpr std::size_t blocks_for_all = 8;
    constexpr std::size_t at_least = 16;
    std::size_t& next = tables.next_calm_;
    for (std::size_t n = std::min(nodes.size(), at_least + nodes.size() / blocks_for_all); n > 0;
         --n) {
        next = next + 1 < nodes.size() ? next + 1 : 0;
        if (!nodes[next].busy) {
            show(next);
        }
    }
}

std::optional<Controllers::Place> Controllers::place(ControllerMappingId mapping) noexcept
{
    RenderGraph* const graph = graphs_.seen_playing();
    if (graph == nullptr) {
        return std::nullopt;
    }
    const ControllerTables& tables = graph->controllers();
    const std::span<const ControllerNode> nodes = tables.controllers_;
    for (std::size_t n = 0; n < nodes.size(); ++n) {
        if (nodes[n].mapping.id == mapping) {
            const ControllerPlace& place = tables.places_[n];
            const auto known = [](const std::atomic<double>& value) {
                const double now = value.load(std::memory_order_relaxed);
                return now >= 0.0 ? std::optional(now) : std::nullopt;
            };
            return Place{.stands = known(place.stands),
                                .heard = known(place.heard),
                                .moves = place.moves.load(std::memory_order_relaxed)};
        }
    }
    return std::nullopt;
}

void Controllers::turn(RenderGraph& current, ControllerNode& node, double position, int steps,
                  std::size_t frame, const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    const ControllerMapping& mapping = node.mapping;
    const double way = node.to - node.from;
    const auto setting = [&](double travel) noexcept EVENFLOW_REALTIME {
        // Its ends exactly as they were set.
        return travel == node.from ? mapping.minimum
               : travel == node.to ? mapping.maximum
                                   : node.range.setting_at(travel);
    };
    const std::optional<double> stands = current.stands_at(node.place);
    double travel = node.from + position * way;
    if (position == 1.0) {
        travel = node.to;
    }
    if (mapping.steps) {
        if (!stands || steps == 0) {
            return;
        }
        double size = mapping.step;
        if (node.range.steps > 1) {
            size = std::max(size, 1.0 / static_cast<double>(node.range.steps - 1));
        }
        // From outside what it covers it comes in without a jump, and goes no further out.
        travel = std::clamp(*stands + (way < 0.0 ? -size : size) * steps,
                            std::min({node.from, node.to, *stands}),
                            std::max({node.from, node.to, *stands}));
    } else if (mapping.control.kind != ControlKind::note
               && mapping.control.kind != ControlKind::program_change && stands && way != 0.0) {
        // Where it put the parameter itself, give or take what the document rounds.
        const double put = node.from + node.pick_up.put() * way;
        constexpr double rounding = 1e-4;
        const bool same = node.range.steps > 1
                              ? node.range.value_at(put) == node.range.value_at(*stands)
                              : std::abs(put - *stands) < rounding;
        const double value = same ? node.pick_up.put() : (*stands - node.from) / way;
        const std::optional<double> to = node.pick_up.move(mapping.pick_up, position, value);
        const bool waited = node.waits_at.has_value();
        node.waits_at.reset();
        if (node.pick_up.waits_at()) {
            node.waits_at = setting(travel);
        }
        node.wait_told = node.wait_told && !waited && !node.waits_at;
        if (!to) {
            return;
        }
        travel = *to == 1.0 ? node.to : node.from + *to * way;
    }
    node.value = setting(travel);
    node.number = ++number_;
    current.controllers().keep_move(node.place, node.number);
    node.layered = current.layered(node.place);
    node.told = false;
    recorder_.tell_hand({.destination = mapping.destination, .value = node.value}, true, block);
    // In the graphs that fade out too.
    graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        graph.take_over_at(&graph == &current ? node.place : graph.place_of(mapping.destination),
                           travel, frame);
    });
}

template <class Function>
void Controllers::for_each_hit(const AudioBlock& block, Function hit) noexcept EVENFLOW_REALTIME
{
    RenderGraph* const current = graphs_.playing();
    if (current == nullptr) {
        return;
    }
    const SceneId selected = selected_scene_.load(std::memory_order_relaxed);
    for (PadNode& node : current->controllers().pads_) {
        if (node.port >= block.midi_inputs.size()) {
            continue;
        }
        const auto from = std::ranges::find(node.scenes, node.mapping.scene.value_or(selected));
        const std::size_t first =
            from != node.scenes.end() ? static_cast<std::size_t>(from - node.scenes.begin()) : 0;
        const auto across = static_cast<std::size_t>(node.mapping.across);
        for (const MidiEvent& event : block.midi_inputs[node.port]->events()) {
            const std::optional<PadMapping::Hit> found =
                event.frame < block.frames ? node.mapping.hit(event.message) : std::nullopt;
            if (found) {
                hit(node, *found, first + found->pad / across, event.frame);
            }
        }
    }
}

void Controllers::launch(const AudioBlock& block, const TransportBlock& transport, ScenePlayer& scenes) noexcept
    EVENFLOW_REALTIME
{
    const bool playing = transport.playing() || transport.launches_wait();
    for_each_hit(block, [&](PadNode& node, const PadMapping::Hit& hit, std::size_t scene,
                            std::uint32_t frame) noexcept EVENFLOW_REALTIME {
        RenderGraph& graph = *graphs_.playing();
        const std::optional<Tick> asked =
            transport.playing() ? std::optional(transport.tick_from(frame)) : std::nullopt;
        std::optional<PadNode::Held>& held = node.held[hit.pad];
        if (held) { // it goes up, or did so unseen
            graph.press_clip(held->track, held->clip, false, asked);
            held.reset();
        }
        if (!hit.down || scene >= node.scenes.size()) {
            return;
        }
        const SceneId row = node.scenes[scene];
        if (!node.mapping.track) {
            if (playing) {
                scenes.launch(row, graph.launch_quantization());
                graph.launch_scene(row, asked, hit.velocity);
                (void)pad_presses_.try_push({.scene = row});
            }
            return;
        }
        const auto across = static_cast<std::size_t>(node.mapping.across);
        const PadNode::Target& target = node.targets[scene * across + hit.pad % across];
        switch (target.kind) {
        case PadNode::Target::Kind::none: break;
        case PadNode::Target::Kind::empty:
            (void)pad_presses_.try_push({.track = target.track, .scene = row});
            break;
        case PadNode::Target::Kind::group:
            if (playing) {
                graph.launch_group(target.track, row, asked, hit.velocity);
            }
            break;
        case PadNode::Target::Kind::clip:
            if (playing) {
                graph.press_clip(target.track, target.clip, true, asked, hit.velocity);
                if (node.mapping.control.kind != ControlKind::program_change) {
                    held = {.track = target.track, .clip = target.clip};
                }
            }
            break;
        }
    });
}

std::vector<PadPress> Controllers::take_pad_presses()
{
    std::vector<PadPress> pressed;
    while (const auto next = pad_presses_.try_pop()) {
        pressed.push_back(*next);
    }
    return pressed;
}

Controllers::Presses Controllers::hear_buttons(const AudioBlock& block, bool runs) noexcept EVENFLOW_REALTIME
{
    Presses heard;
    struct Passes { // after the block
        double& seconds;
        double length;
        ~Passes() { seconds += length; }
    } const passes{seconds_, block.frames / rate_};
    RenderGraph* const current = graphs_.playing();
    if (current == nullptr) {
        return heard;
    }
    for (TriggerNode& node : current->controllers().triggers_) {
        if (node.port >= block.midi_inputs.size()) {
            continue;
        }
        const ControlTrigger& trigger = node.trigger;
        const auto act = [&](bool down, std::uint32_t frame) noexcept EVENFLOW_REALTIME {
            (void)presses_.try_push({.trigger = trigger.id,
                                     .down = down,
                                     .mapping = node.mapping,
                                     .seconds = seconds_ + frame / rate_});
            if (trigger.does == ControlTrigger::Does::stop_all_sound && down) {
                heard.silences = true;
            }
            const bool plays = trigger.follows ? down : !runs;
            if (trigger.does == ControlTrigger::Does::play_or_stop && (down || trigger.follows)
                && plays != runs) {
                runs = plays;
                // Of two in one block the last counts.
                const std::optional<std::uint32_t> other = plays ? heard.stops : heard.plays;
                heard.plays.reset();
                heard.stops.reset();
                if (!other) {
                    (plays ? heard.plays : heard.stops) = frame;
                }
            }
        };
        for (const MidiEvent& event : block.midi_inputs[node.port]->events()) {
            const std::optional<bool> down =
                event.frame < block.frames ? trigger.pressed(event.message) : std::nullopt;
            if (!down) {
                continue;
            }
            if (trigger.control.kind == ControlKind::program_change) {
                act(true, event.frame); // it is never let go
                if (!trigger.follows) {
                    act(false, event.frame);
                }
            } else if (*down != std::exchange(node.down, *down)) {
                act(*down, event.frame);
            }
        }
    }
    // A launch starts the transport too (TR-3).
    for_each_hit(block, [&](const PadNode& node, const PadMapping::Hit& hit, std::size_t scene,
                            std::uint32_t frame) noexcept EVENFLOW_REALTIME {
        if (!hit.down || scene >= node.scenes.size() || heard.launches) {
            return;
        }
        const auto across = static_cast<std::size_t>(node.mapping.across);
        using Kind = PadNode::Target::Kind;
        const Kind kind = node.mapping.track ? node.targets[scene * across + hit.pad % across].kind
                                             : Kind::group;
        if (kind == Kind::clip || kind == Kind::group) {
            heard.launches = frame;
        }
    });
    return heard;
}

std::vector<ControlPress> Controllers::take_presses()
{
    std::vector<ControlPress> pressed;
    while (const auto next = presses_.try_pop()) {
        pressed.push_back(*next);
    }
    return pressed;
}

void Controllers::report(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    for (std::size_t port = 0; port < block.midi_inputs.size(); ++port) {
        for (const MidiEvent& event : block.midi_inputs[port]->events()) {
            // With no room left there is enough to tell the control by.
            (void)heard_.try_push(
                {.port = static_cast<std::uint32_t>(port), .message = event.message});
        }
    }
}

std::vector<Controllers::Heard> Controllers::take_heard()
{
    std::vector<Heard> heard;
        while (const auto next = heard_.try_pop()) {
        if (hears_.load(std::memory_order_relaxed) && next->port < inputs_.size()
            && inputs_[next->port].remote) {
            heard.push_back({.port = inputs_[next->port].name, .message = next->message});
        }
    }
    return heard;
}

std::vector<WaitingControl> Controllers::waiting() const
{
    std::vector<WaitingControl> waiting;
    for (const WaitingControl& each : waiting_) {
        const bool there =
            project_
            && std::ranges::any_of(project_->controller_mappings(),
                                   [&each](const ControllerMapping& mapping) {
                                       return mapping.pick_up != PickUpMode::jump && !mapping.steps
                                              && mapping.id == each.mapping
                                              && mapping.destination == each.destination;
                                   });
        if (there) {
            waiting.push_back(each);
        }
    }
    return waiting;
}

std::vector<ControlMove> Controllers::take_moves()
{
    // What was given out is the parameter's own by now.
    for (const ControllerMove& each : std::exchange(moved_, {})) {
        unsent_hands_.push_back({.control = {.destination = each.move.destination},
                                 .holds = false,
                                 .unless_after = each.number});
    }
    send_hands();
    std::vector<ControllerMove> latest;
    while (const auto next = moves_.try_pop()) {
        std::erase_if(waiting_, [&next](const WaitingControl& each) {
            return each.mapping == next->mapping;
        });
        if (next->waits_at) {
            waiting_.push_back({.mapping = next->mapping,
                                .destination = next->move.destination,
                                .at = *next->waits_at});
        }
        if (next->number == 0) {
            continue;
        }
        const auto same = std::ranges::find_if(latest, [&next](const ControllerMove& each) {
            return each.move.destination == next->move.destination;
        });
        if (same == latest.end()) {
            latest.push_back(*next);
        } else if (next->number > same->number) {
            *same = *next;
        }
    }
    std::vector<ControlMove> own;
    for (const ControllerMove& each : latest) {
        const ModulationDestination& destination = each.move.destination;
        if (!project_ || !project_->has(destination)) {
            continue;
        }
        const auto held = std::ranges::find(held_, destination, &HeldControl::destination);
        if (held != held_.end()) {
            held->value = each.move.value;
        } else if (each.layered || recorder_.state().now) {
            held_.push_back({.destination = destination,
                             .value = each.move.value,
                             .alone = !is_driven(*project_, destination)});
        } else {
            moved_.push_back(each);
            own.push_back(each.move);
        }
    }
    return own;
}

std::vector<ModulationDestination> Controllers::by_hand(const Project& project) const
{
    std::vector<ModulationDestination> by_hand;
    for (const HeldControl& control : held_) {
        if (control.alone) {
            by_hand.push_back(control.destination);
        }
    }
    for (const ControllerMapping& mapping : project.controller_mappings()) {
        const bool listens = std::ranges::any_of(
            inputs_, [&mapping](const MidiInputPort& port) {
                return port.remote && port.name == mapping.port;
            });
        if (listens && std::ranges::find(by_hand, mapping.destination) == by_hand.end()) {
            by_hand.push_back(mapping.destination); // with a place for its hand
        }
    }
    return by_hand;
}

} // namespace evenflow::engine
