// SPDX-License-Identifier: AGPL-3.0-or-later

#include "graph_builder.hpp"

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

namespace evenflow::engine {

void GraphBuilder::add_modulator(const Modulator& modulator, std::optional<TrackId> owner)
{
    const DestinationValues::SourceIndex source =
        graph_.destinations_.add_modulator(modulator);
    if (project_.per_voice(modulator.id)) {
        graph_.destinations_.set_voices(source, graph_.find(*owner)->playing.voices);
        graph_.destinations_.set_source_lateness(source, graph_.find(*owner)->input_latency);
    }
    if (modulator.follower() != nullptr) {
        followers_.emplace_back(source, owner);
    }
    const auto heard = std::ranges::find_if(graph_.heard_notes_, [&modulator](const auto& each) {
        return each->input == NotesInput{modulator.id};
    });
    if (heard != graph_.heard_notes_.end() && !project_.per_voice(modulator.id)) {
        (*heard)->module = source;
        if (!(*heard)->needs.empty()) {
            graph_.destinations_.set_feed(source, (*heard)->needs, **heard);
        }
        std::size_t late = 0;
        for (const HeardNotes::From& from : (*heard)->from) {
            late = std::max(late, from.track != nullptr ? from.track->input_latency : 0);
        }
        graph_.destinations_.set_source_lateness(source, late);
    }
}

// Every Destination is known by now, and every voice that is a Source; the Amounts come last.
void GraphBuilder::add_sources()
{
    for (const Modulator& modulator : project_.modulators()) {
        add_modulator(modulator, std::nullopt);
    }
    const auto add_modulators = [&](const Track& track, TrackId id) {
        for_each_modulators(track, [&](const std::vector<Modulator>& modulators, const auto&) {
            for (const Modulator& modulator : modulators) {
                add_modulator(modulator, id);
            }
        });
    };
    add_modulators(project_.main(), main_track);
    for (const Track& track : project_.tracks()) {
        add_modulators(track, track.id);
    }
    // Random values of its own for the notes of each track (VOX-2).
    for (TrackNode& node : graph_.tracks_) {
        node.playing.voices = NoteVoices(static_cast<std::uint64_t>(node.id));
    }
    for (TrackNode& node : graph_.tracks_) {
        if (node.late_notes) { // so that they are dealt, whoever hears them
            add_note_value({.track = node.id, .value = NoteValue::gate});
        }
    }
    for (const auto& heard : graph_.heard_notes_) {
        // So with what CV plays in a Layer: a Source that nothing hears, by the Layer's id.
        const auto* const layer = std::get_if<LayerId>(&heard->input);
        if (layer != nullptr && !heard->needs.empty()) {
            (void)graph_.destinations_.add_source(
                ModuleOutput{ModulatorId{static_cast<std::uint64_t>(*layer)}}, heard->needs,
                *heard);
        }
    }
    for (const ModulationAmount& amount : project_.amounts()) {
        if (graph_.destinations_.has(amount.source)) {
            continue;
        }
        if (const auto* const note = std::get_if<NoteValueSource>(&amount.source)) {
            add_note_value(*note);
        } else if (const auto* const launches = std::get_if<LaunchSource>(&amount.source)) {
            add_launches(*launches);
        } else if (std::holds_alternative<TransportSource>(amount.source)) {
            graph_.destinations_.add_source(amount.source);
        } else if (const auto* const gate = std::get_if<OpenGateSource>(&amount.source)) {
            if (EffectNode* const effect = graph_.effect_node(gate->device); effect != nullptr) {
                graph_.gates_.push_back({.source = graph_.destinations_.add_source(*gate),
                                         .effect = effect,
                                         .of_notes = false});
            }
        }
    }
    add_macros(project_.main());
    for (const Track& track : project_.tracks()) {
        add_macros(track);
    }
}

void GraphBuilder::connect_amounts(const std::vector<ModulationAmount>& to_cv_outs)
{
    graph_.destinations_.set_limit(project_.cv_limit());
    std::vector<ModulationAmount> amounts = project_.amounts();
    amounts.insert(amounts.end(), to_cv_outs.begin(), to_cv_outs.end());
    graph_.destinations_.connect(amounts);
    for (const AutomationLane& lane : project_.lanes()) {
        const std::optional<TrackId> on = project_.track_of(lane.destination);
        TrackNode* const track = on && *on != main_track ? graph_.find(*on) : nullptr;
        // Those of Groups, Returns, Main and the Project always count (AUT-9).
        const bool rests =
            track != nullptr
            && std::ranges::any_of(project_.tracks(), [&](const Track& each) {
                   return each.id == *on && !sums_tracks(each.kind);
               });
        for (const DestinationValues::Index place : graph_.destinations_.add_lane(lane)) {
            if (rests) {
                graph_.lanes_.push_back({.track = track, .place = place});
            }
        }
    }
    for (const ModulationDestination& destination : from_.by_hand) {
        graph_.destinations_.set_by_hand(destination);
    }
    for (const ControllerMapping& mapping : project_.controller_mappings()) {
        const auto port =
            std::ranges::find(device_.midi_inputs, mapping.port, &MidiInputPort::name);
        const auto range = graph_.destinations_.values_of(mapping.destination);
        if (port == device_.midi_inputs.end() || !port->remote || !range) {
            continue;
        }
        const auto travel = [&range](double end) {
            return std::clamp(range->travel_of_setting(end), 0.0, 1.0);
        };
        graph_.controllers_.push_back(
            {.mapping = mapping,
             .place = graph_.destinations_.place_of(mapping.destination),
             .port = static_cast<std::size_t>(port - device_.midi_inputs.begin()),
             .range = *range,
             .from = travel(mapping.minimum),
             .to = travel(mapping.maximum)});
    }
    graph_.controller_places_ = std::vector<ControllerPlace>(graph_.controllers_.size());
    for (const ControllerNode& node : graph_.controllers_) {
        graph_.last_moves_.resize(std::max(graph_.last_moves_.size(), node.place + 1));
    }
    graph_.busy_controllers_.resize(graph_.controllers_.size());
    std::iota(graph_.busy_controllers_.begin(), graph_.busy_controllers_.end(), std::size_t{0});
    for (std::size_t n = 0; n < graph_.controllers_.size(); ++n) {
        const ControlMessages& control = graph_.controllers_[n].mapping.control;
        for (std::size_t number = 0; number < graph_.controllers_by_number_.size(); ++number) {
            if (control.can_start_with(number)) {
                graph_.controllers_by_number_[number].push_back(n);
            }
        }
    }
}

// Only the Macros that are mapped: the others move nothing and are moved by nothing.
void GraphBuilder::add_macros(const Track& track)
{
    for_each_device(track.devices, [&](const Device& device) {
        const auto* const stack = std::get_if<StackDevice>(&device);
        if (stack == nullptr) {
            return;
        }
        for (const Macro& macro : stack->macros) {
            const bool mapped = std::ranges::any_of(
                project_.amounts(), [&macro](const ModulationAmount& amount) {
                    return amount.source == ModulationSource{macro.id}
                           || amount.destination
                                  == ModulationDestination{MacroDestination{macro.id}};
                });
            if (mapped) {
                graph_.macros_.push_back({.id = macro.id,
                                   .index = graph_.destinations_.add_macro(macro.id, macro.value)});
                graph_.macros_.back().value->store(macro.value, std::memory_order_relaxed);
            }
        }
    });
}

void GraphBuilder::add_note_value(const NoteValueSource& value)
{
    TrackNode* const track = graph_.find(value.track);
    if (track == nullptr) {
        return;
    }
    LateNotes* const late = track->late_notes.get();
    const DestinationValues::SourceIndex source =
        late != nullptr ? graph_.destinations_.add_note_value(value, late->needs, *late)
                        : graph_.destinations_.add_note_value(value);
    graph_.destinations_.set_voices(source, track->playing.voices);
    graph_.destinations_.set_source_lateness(source, track->input_latency);
    if (value.value == NoteValue::gate) {
        track->notes_sent.prepare();
        graph_.gates_.push_back({.source = source, .track = track, .of_notes = true});
    }
}

void GraphBuilder::add_launches(const LaunchSource& launches)
{
    if (TrackNode* const track = graph_.find(launches.track); track != nullptr) {
        graph_.gates_.push_back(
            {.source = graph_.destinations_.add_source(launches), .track = track, .of_notes = false});
    }
}

// Each works as a CV level that stands at 0 V and has the module's voltage patched to it, by the
// module's id, which no Device has. Returns those cables.
std::vector<ModulationAmount> GraphBuilder::add_hardware_cv_outs()
{
    std::vector<ModulationAmount> amounts;
    const auto add = [&](const Modulator& modulator, const TrackNode* track) {
        const auto* const out = std::get_if<HardwareCvOut>(&modulator.kind);
        if (out == nullptr) {
            return;
        }
        const auto line = std::ranges::find(graph_.cv_lines_, out->output, &CvLine::name);
        if (out->output.empty() || line == graph_.cv_lines_.end()) {
            return;
        }
        const auto id = static_cast<std::uint64_t>(modulator.id);
        const CvLevelDestination level{DeviceId{id}};
        graph_.cv_levels_.push_back(
            {.id = level.device,
             .line = static_cast<std::size_t>(line - graph_.cv_lines_.begin()),
             .level = graph_.destinations_.add(level, DestinationRange::cv_level(line->span_volts)),
             .track_delay = track != nullptr ? track->own_delay : 0});
        // At full strength 5 V move a control by all of its range.
        amounts.push_back({.id = AmountId{id},
                           .source = modulator.id,
                           .destination = level,
                           .strength = 5.0 / (2.0 * line->span_volts)});
    };
    const auto add_all = [&](const std::vector<Modulator>& modulators, const TrackNode* track) {
        for (const Modulator& modulator : modulators) {
            add(modulator, track);
        }
    };
    add_all(project_.modulators(), nullptr);
    const auto add_of = [&](const Track& track, const TrackNode* node) {
        for_each_modulators(track, [&](const std::vector<Modulator>& modulators, const auto&) {
            add_all(modulators, node);
        });
    };
    add_of(project_.main(), nullptr);
    for (const Track& track : project_.tracks()) {
        add_of(track, graph_.find(track.id));
    }
    return amounts;
}

void GraphBuilder::link_clips()
{
    for (const Track& track : project_.tracks()) {
        std::vector<std::pair<ModulationDestination, std::vector<CurveOfClip>>> all;
        for (const Slot& slot : track.slots) {
            if (slot.empty()) {
                continue;
            }
            const ClipId clip = slot.clip->id;
            for (const ClipAutomation& automation :
                 slot.clip->automation) {
                auto of_it = std::ranges::find_if(all, [&automation](const auto& each) {
                    return each.first == automation.curve.destination;
                });
                if (of_it == all.end()) {
                    of_it = all.insert(all.end(), {automation.curve.destination, {}});
                }
                of_it->second.push_back({.points = automation.curve.shared_points(),
                                         .clip = clip,
                                         .length = automation.length});
            }
        }
        const std::vector<ModulatorId> sources = project_.clip_modulation(track.id);
        TrackNode* const node = all.empty() && sources.empty() ? nullptr : graph_.find(track.id);
        if (node == nullptr) {
            continue;
        }
        RenderGraph::ClipLink link{.track = node, .places = {}, .sources = {}, .parts = {}};
        for (const ModulatorId id : sources) {
            std::vector<CurveOfClip> curves;
            const auto add = [&curves, id](const auto& holder) {
                if (holder.clip.empty()) {
                    return;
                }
                const std::vector<ClipCurve>& own =
                    holder.clip->curves;
                const auto curve = std::ranges::find(own, id, &ClipCurve::source);
                if (curve != own.end()) {
                    curves.push_back(
                        {.points = curve->points,
                         .clip = holder.clip->id,
                         .length = curve->length});
                }
            };
            std::ranges::for_each(track.slots, add);
            std::ranges::for_each(track.timeline, add);
            const DestinationValues::SourceIndex source = graph_.destinations_.source_of(id);
            graph_.destinations_.set_clip_curves(source, curves);
            link.sources.push_back(source);
        }
        for (const auto& [destination, clips] : all) {
            const auto places = graph_.destinations_.add_clip_automation(destination, clips);
            link.places.insert(link.places.end(), places.begin(), places.end());
        }
        link.parts.resize(ClipPlaces::most_parts);
        graph_.clip_links_.push_back(std::move(link));
    }
}

void GraphBuilder::set_uses()
{
    // Users: 0 for the block's start, then each track, then Main, then the CV outputs
    // (DestinationValues::schedule()).
    const std::size_t main_user = graph_.tracks_.size() + 1;
    const auto user_of = [&](const TrackNode* track) {
        return track != nullptr ? static_cast<std::size_t>(track - graph_.tracks_.data()) + 1
                                : main_user;
    };
    for (TrackNode& track : graph_.tracks_) {
        const std::size_t user = user_of(&track);
        for (const DestinationValues::Index strip : {track.volume, track.pan, track.mute}) {
            graph_.destinations_.set_use(strip, {.user = user, .pass = 2});
        }
        if (track.crossfader) {
            graph_.destinations_.set_use(*track.crossfader, {.user = user, .pass = 2});
        }
        track.chain.set_use(graph_.destinations_, {.user = user, .pass = 1});
        for (const SendNode& send : track.sends) {
            // What takes it in reads them as its sound is rendered; one that closes a
            // loop, after all the tracks.
            const DestinationUse there{
                .user = send.closes_loop ? main_user : user_of(send.target), .pass = 0};
            if (send.kind == SendNode::Kind::send) {
                graph_.destinations_.set_use(send.level, there);
            }
            if (send.kind == SendNode::Kind::send || send.uses_strip()) {
                for (const DestinationValues::Index reading : send.strip_readings) {
                    graph_.destinations_.set_use(reading, there);
                }
                if (send.crossfader) {
                    graph_.destinations_.set_use(*send.crossfader, there);
                }
            }
        }
    }
    graph_.main_.chain.set_use(graph_.destinations_, {.user = main_user, .pass = 1});
    graph_.destinations_.set_use(graph_.main_.volume, {.user = main_user, .pass = 2});
    graph_.destinations_.set_use(graph_.main_.crossfader, {.user = main_user, .pass = 2});
    graph_.destinations_.set_use(graph_.main_.groove_amount, {.user = main_user, .pass = 2});
    for (const CvLevelNode& node : graph_.cv_levels_) {
        graph_.destinations_.set_use(node.level, {.user = main_user + 1, .pass = 0});
    }
}

void GraphBuilder::wire_followers()
{
    if (followers_.empty()) {
        return;
    }
    const std::size_t main_user = graph_.tracks_.size() + 1;
    for (const auto& [source, owner] : followers_) {
        const Follower& follower = *graph_.destinations_.follower(source);
        // By default its own track, or Main for the Project's (FOL-1).
        const std::optional<TrackId> heard = follower.source ? follower.source : owner;
        TrackNode* track = nullptr;
        if (heard && *heard != main_track) {
            track = graph_.find(*heard);
            if (track == nullptr) {
                continue; // it listens to nothing
            }
        }
        graph_.taps_.push_back({.source = source,
                         .track = track,
                         .tap = follower.tap,
                         .left = {},
                         .right = {},
                         .sounds = false});
        if (track == nullptr) {
            continue; // Main comes after every track
        }
        // Each track it moves comes after it, unless its sound goes into it.
        for (const std::size_t user : graph_.destinations_.users_reached(source)) {
            if (user == 0 || user > graph_.tracks_.size()) {
                continue;
            }
            TrackNode* const moved = &graph_.tracks_[user - 1];
            if (moved != track && std::ranges::find(track->followed_by, moved)
                                      == track->followed_by.end()
                && !leads_to(moved->id, track->id)) {
                track->followed_by.push_back(moved);
            }
        }
    }
    // The stages the tracks have in this graph alone; with others, they may have
    // other ones (check_stages()).
    RenderGraph* alone = &graph_;
    graph_.stage_count_ = connect_mix({&alone, 1}, 0);
    std::vector<std::size_t> stages(graph_.tracks_.size() + 3, 0);
    for (std::size_t n = 0; n < graph_.tracks_.size(); ++n) {
        graph_.tracks_[n].own_stage = graph_.tracks_[n].place.stage;
        stages[n + 1] = graph_.tracks_[n].own_stage;
    }
    stages[main_user] = graph_.stage_count_;
    stages[main_user + 1] = graph_.stage_count_ + 1;
    graph_.splits_.assign(graph_.stage_count_, false);
    for (const RenderGraph::FollowerTap& tap : graph_.taps_) {
        const std::size_t pass = tap.tap == TapPoint::before_effects  ? 0
                                 : tap.tap == TapPoint::after_effects ? 1
                                                                      : 2;
        std::size_t lateness = 0;
        if (const TrackNode* const track = tap.track) {
            const std::size_t latenesses[] = {
                track->input_latency, track->input_latency + track->chain.latency().running,
                track->strip_lateness};
            lateness = latenesses[pass];
            if (pass < 2) {
                graph_.splits_[track->own_stage] = true;
            }
        } else {
            const std::size_t latenesses[] = {
                graph_.main_.input_latency,
                graph_.main_.input_latency + graph_.main_.chain.latency().running,
                graph_.latency_};
            lateness = latenesses[pass];
        }
        graph_.destinations_.set_tap(tap.source,
                              {.user = tap.track != nullptr
                                           ? static_cast<std::size_t>(tap.track - graph_.tracks_.data()) + 1
                                           : main_user,
                               .pass = pass},
                              lateness);
    }
    graph_.destinations_.schedule(stages);
}

} // namespace evenflow::engine
