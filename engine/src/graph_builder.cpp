// SPDX-License-Identifier: AGPL-3.0-or-later

#include "graph_builder.hpp"

#include "next_action_node.hpp"
#include "track_launches.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace evenflow::engine {

std::unique_ptr<RenderGraph> build_graph(const GraphSources& from)
{
    return GraphBuilder(from).build();
}

GraphBuilder::GraphBuilder(const GraphSources& from)
    : from_(from), project_(from.project), device_(from.device),
      made_(new RenderGraph(from.project.tracks().size(), from.device.cv_outputs.size(),
                            from.device.hardware_outputs.size(), from.sample_rate)),
      graph_(*made_), curves_(from.project.lanes())
{
    for (const Track& track : project_.tracks()) {
        for (const Slot& slot : track.slots) {
            if (slot.empty()) {
                continue;
            }
            for (const ClipAutomation& automation :
                 slot.clip->automation) {
                curves_.push_back(automation.curve);
            }
        }
    }
    for (const ModulationDestination& destination : from_.by_hand) {
        curves_.emplace_back(destination, AutomationPoints{{}});
    }
}

std::unique_ptr<RenderGraph> GraphBuilder::build()
{
    graph_.destinations_.set_cv_inputs(device_.cv_inputs);
    graph_.destinations_.set_tuning(project_.tuning().tuning().get());
    add_song();
    add_ports();
    add_cv_lines();
    link_late_notes();
    link_heard_notes();
    graph_.main_.crossfader =
        graph_.destinations_.add(CrossfaderDestination{}, DestinationRange::crossfader());
    graph_.main_.groove_amount = graph_.destinations_.add(GrooveAmountDestination{},
                                                          DestinationRange::groove_amount());
    for (std::size_t n = 0; n < project_.tracks().size(); ++n) {
        add_track(project_.tracks()[n], graph_.tracks_[n]);
        add_slots(project_.tracks()[n], n);
    }
    finish_scenes();
    add_main_devices(project_.main().devices, graph_.main_.chain);
    graph_.main_.volume =
        graph_.destinations_.add(MainVolumeDestination{}, DestinationRange::volume());
    const std::vector<ModulationAmount> to_cv_outs = add_hardware_cv_outs();
    join_tracks();
    join_hardware();
    route_notes();
    find_loops();
    leave_early();
    compensate_latency();
    add_sources();
    connect_amounts(to_cv_outs);
    link_clips();
    set_uses();
    wire_followers();
    note_taken_tracks();
    graph_.follow_modulated_levels();
    graph_.set_mixer(project_);
    set_cv_levels();
    graph_.main_.chain.measure_at(from_.sample_rate);
    for (TrackNode& track : graph_.tracks_) {
        track.chain.measure_at(from_.sample_rate);
    }
    return std::move(made_);
}

void GraphBuilder::add_song()
{
    graph_.project_quantization_ = project_.launch_quantization();
    graph_.song_ = project_.tempo_map();
    graph_.range_ = project_.loop_range();
    if (project_.loops()) {
        graph_.loop_ = graph_.range_;
    }
    for (const Place& place : project_.places()) {
        if (place.stops) {
            graph_.stops_.push_back(place.at);
        }
    }
    for (const Scene& scene : project_.scenes()) {
        graph_.scenes_.push_back(SceneNode{.id = scene.id,
                                    .tempo = scene.tempo,
                                    .time_signature = scene.time_signature,
                                    .entries = {}});
    }
}

std::int64_t GraphBuilder::frames_of(double milliseconds) const
{
    return std::int64_t{std::llround(milliseconds * from_.sample_rate / 1000.0)};
}

void GraphBuilder::add_ports()
{
    for (const MidiOutputPort& port : device_.midi_outputs) {
        graph_.midi_outputs_.push_back({.sends_clock = port.sync,
                                 .used = port.sync,
                                 .offset = frames_of(port.offset_ms)});
    }
    for (const MidiInputPort& port : device_.midi_inputs) {
        if (port.sync) {
            graph_.clock_source_.midi_input = graph_.midi_input_delays_.size();
            graph_.clock_offset_ = frames_of(port.offset_ms);
        }
        graph_.midi_inputs_mpe_.push_back(port.mpe ? 1 : 0);
        graph_.midi_inputs_early_.push_back(std::max<std::int64_t>(0, -frames_of(port.offset_ms)));
        graph_.midi_input_delays_.push_back(
            static_cast<std::size_t>(std::max<std::int64_t>(0, frames_of(port.offset_ms))));
    }
    const auto add_button = [this](TriggerNode node) {
        const auto port =
            std::ranges::find(device_.midi_inputs, node.trigger.port, &MidiInputPort::name);
        if (port != device_.midi_inputs.end() && port->remote) {
            node.port = static_cast<std::size_t>(port - device_.midi_inputs.begin());
            graph_.controllers_.add(std::move(node));
        }
    };
    for (const ControlTrigger& trigger : device_.triggers) {
        add_button({.trigger = trigger});
    }
    for (const SwitchMapping& mapping : project_.switch_mappings()) {
        add_button({.trigger = {.port = mapping.port,
                                .control = mapping.control,
                                .follows = mapping.follows},
                    .mapping = mapping.id,
                    .passes_on = mapping.passes_on});
    }
    add_pads();
    for (std::size_t n = 0; n < device_.hardware_outputs.size(); ++n) {
        graph_.hardware_[n].left = device_.hardware_outputs[n].left;
        graph_.hardware_[n].right = device_.hardware_outputs[n].right;
    }
}

void GraphBuilder::add_pads()
{
    using Kind = PadNode::Target::Kind;
    for (const PadMapping& mapping : project_.pad_mappings()) {
        const auto port =
            std::ranges::find(device_.midi_inputs, mapping.port, &MidiInputPort::name);
        if (port == device_.midi_inputs.end() || !port->remote) {
            continue;
        }
        const auto across = static_cast<std::size_t>(mapping.across);
        PadNode node;
        node.mapping = mapping;
        node.port = static_cast<std::size_t>(port - device_.midi_inputs.begin());
        node.held.resize(across * static_cast<std::size_t>(mapping.down));
        for (const Scene& scene : project_.scenes()) {
            node.scenes.push_back(scene.id);
        }
        if (mapping.track) {
            node.targets.resize(node.scenes.size() * across);
            const std::vector<Track>& tracks = project_.tracks();
            const auto first = std::ranges::find(tracks, *mapping.track, &Track::id);
            const auto left = static_cast<std::size_t>(tracks.end() - first);
            for (std::size_t n = 0; n < std::min(across, left); ++n) {
                const Track& track = first[static_cast<std::ptrdiff_t>(n)];
                if (track.kind == TrackKind::return_track) {
                    break;
                }
                for (std::size_t scene = 0; scene < node.scenes.size(); ++scene) {
                    PadNode::Target& target = node.targets[scene * across + n];
                    target.track = track.id;
                    if (track.kind == TrackKind::group) {
                        target.kind = Kind::group;
                    } else if (track.slots[scene].empty()) {
                        target.kind = Kind::empty;
                    } else {
                        target.kind = Kind::clip;
                        target.clip = track.slots[scene].clip->id;
                    }
                }
            }
        }
        graph_.controllers_.add(std::move(node));
    }
}

void GraphBuilder::add_cv_lines()
{
    for (std::size_t n = 0; n < device_.cv_outputs.size(); ++n) {
        const CvOutput& output = device_.cv_outputs[n];
        CvLine& line = graph_.cv_lines_[n];
        line.name = output.name;
        line.channel = output.channel;
        line.span_volts = output.span_volts;
        line.calibration = output.calibration;
        line.test_volts = output.test_volts;
    }
}

// Where a track's sound goes, as the Project has it (TRK-20).
WayOut GraphBuilder::way_out(const Track& track, const TrackNode* group) const
{
    switch (track.audio_output.kind) {
    case AudioOutput::Kind::main_or_group:
        break;
    case AudioOutput::Kind::hardware: {
        const auto found =
            std::ranges::find(device_.hardware_outputs, track.audio_output.hardware,
                              &HardwareOutput::name);
        return found != device_.hardware_outputs.end()
                   ? WayOut{.to = WayOut::To::hardware, .track = {}, .channel = found->left}
                   : WayOut{.to = WayOut::To::nowhere, .track = {}, .channel = 0};
    }
    case AudioOutput::Kind::track:
        return WayOut{.to = WayOut::To::track, .track = track.audio_output.track, .channel = 0};
    case AudioOutput::Kind::sends_only:
        return WayOut{.to = WayOut::To::nowhere, .track = {}, .channel = 0};
    }
    return group != nullptr ? WayOut{.to = WayOut::To::track, .track = group->id, .channel = 0}
                            : WayOut{};
}

void GraphBuilder::add_track(const Track& track, TrackNode& node)
{
    node.id = track.id;
    node.own_delay = track.delay.frames(from_.sample_rate);
    node.volume = graph_.destinations_.add(TrackVolumeDestination{track.id},
                                    DestinationRange::volume());
    node.pan = graph_.destinations_.add(TrackPanDestination{track.id}, DestinationRange::pan());
    node.mute = graph_.destinations_.add(TrackMuteDestination{track.id}, DestinationRange::mute());
    node.strip.follow(graph_.destinations_, node.volume, node.pan, node.mute);
    if (track.mixer.side != CrossfadeSide::none) {
        node.crossfader = crossfader_for(track.id, 0);
        node.strip.cross_with(*node.crossfader);
    }
    add_sends(track, node);
    node.kind = track.kind;
    node.input_monitor = track.audio_input.monitor;
    node.takes_main = track.audio_input.main;
    if (const auto input = std::ranges::find(device_.hardware_inputs, track.audio_input.hardware,
                                             &HardwareInput::name);
        input != device_.hardware_inputs.end()) {
        node.hardware_input = InputChannels{.left = input->left, .right = input->right};
    }
    // It comes earlier in the Project, so it is compiled by now.
    node.group = track.group ? graph_.find(*track.group) : nullptr;
    node.output = way_out(track, node.group);
    add_devices(track, node);
    add_cv_lanes(node);
    // What other tracks take of its plugins' further outputs (PLG-60).
    for (const SendNode& send : node.sends) {
        if (send.output) {
            node.chain.take(*send.output);
        }
    }
    add_midi(track, node);
    const ClipCompiler clips(project_, from_.select, from_.stretchers);
    node.clips = clips.grid(track, from_.recordings);
    node.timeline = clips.timeline(track);
    graph_.holds_recordings_ =
        graph_.holds_recordings_
        || std::ranges::any_of(node.clips,
                               [](const ClipNode& clip) { return clip.recording != nullptr; });
}

// The crossfader is read by many tracks, and by each Send of theirs, in the time of each.
DestinationValues::Index GraphBuilder::crossfader_for(TrackId track, std::uint64_t reading)
{
    constexpr std::uint64_t spread = 0x9e37'79b9'7f4a'7c15;
    const std::uint64_t mixed = (static_cast<std::uint64_t>(track) * spread) ^ (reading + 1);
    return graph_.destinations_.add_reading(graph_.main_.crossfader, mixed * spread | 1U);
}

void GraphBuilder::add_sends(const Track& track, TrackNode& node)
{
    // One that is at -inf and stays there is not there at all (SEND-7).
    std::vector<TrackId> sent_to;
    for (const Send& send : track.sends) {
        const ModulationDestination level = SendLevelDestination{track.id, send.to};
        if (send.level_db > MixerStrip::min_volume_db
            || std::ranges::find(project_.amounts(), level, &ModulationAmount::destination)
                   != project_.amounts().end()
            || std::ranges::find(curves_, level, &AutomationLane::destination)
                   != curves_.end()) {
            sent_to.push_back(send.to);
        }
    }
    // The Audio Tracks that take it in (TRK-23).
    std::vector<const Track*> takers;
    for (const Track& taker : project_.tracks()) {
        if (taker.audio_input.track == track.id) {
            takers.push_back(&taker);
        }
    }
    // The devices that listen to it (SIDE-1), and whose they are.
    struct Listener {
        DeviceId device{};
        TapPoint tap{};
        TrackId owner{};
    };
    std::vector<Listener> listeners;
    const auto add_listeners = [&](const Track& owner) {
        if (!owner.has_sound()) {
            return; // it has no chain
        }
        for_each_device(owner.devices, [&](const Device& device) {
            const Sidechain* const sidechain = engine::sidechain_of(device);
            if (sidechain != nullptr && sidechain->source == track.id) {
                listeners.push_back(
                    {.device = id_of(device), .tap = sidechain->tap, .owner = owner.id});
            }
        });
    };
    std::ranges::for_each(project_.tracks(), add_listeners);
    add_listeners(project_.main());
    // What the strip does, in the time of where it is heard.
    const auto follow_strip = [&](SendNode& send) {
        // A track can listen in several places, each in its own time.
        constexpr std::uint64_t of_device = std::uint64_t{1} << 63;
        const auto reading = send.kind == SendNode::Kind::sidechain
                                 ? of_device | static_cast<std::uint64_t>(send.listener)
                                 : static_cast<std::uint64_t>(send.to);
        send.strip_readings = {graph_.destinations_.add_reading(node.volume, reading),
                               graph_.destinations_.add_reading(node.pan, reading),
                               graph_.destinations_.add_reading(node.mute, reading)};
        const auto [volume, pan, mute] = send.strip_readings;
        send.strip.follow(graph_.destinations_, volume, pan, mute);
        if (track.mixer.side != CrossfadeSide::none) {
            send.crossfader = crossfader_for(track.id, reading);
            send.strip.cross_with(*send.crossfader);
        }
    };
    node.sends =
        std::vector<SendNode>(sent_to.size() + takers.size() + listeners.size());
    for (std::size_t n = 0; n < listeners.size(); ++n) {
        SendNode& side = node.sends[sent_to.size() + takers.size() + n];
        side.kind = SendNode::Kind::sidechain;
        side.to = listeners[n].owner;
        side.listener = listeners[n].device;
        side.tap = listeners[n].tap;
        if (side.uses_strip()) {
            follow_strip(side);
        }
    }
    for (std::size_t n = 0; n < takers.size(); ++n) {
        SendNode& input = node.sends[sent_to.size() + n];
        input.to = takers[n]->id;
        input.kind = SendNode::Kind::input;
        input.tap = takers[n]->audio_input.tap;
        input.output = takers[n]->audio_input.output;
        if (input.uses_strip()) {
            follow_strip(input);
        }
    }
    for (std::size_t n = 0; n < sent_to.size(); ++n) {
        SendNode& send = node.sends[n];
        send.to = sent_to[n];
        send.values = &graph_.destinations_;
        send.level = graph_.destinations_.add(SendLevelDestination{track.id, send.to},
                                       DestinationRange::send_level());
        follow_strip(send);
    }
}

void GraphBuilder::add_midi(const Track& track, TrackNode& node)
{
    // With an Instrument, the notes are for it alone (TRK-12).
    if (instrument_position_taken(track.devices)) {
        node.midi_destination = MidiDestination{.instruments = node.id, .source = node.id};
    }
    if (track.midi_output && !track.midi_output->track
        && !instrument_position_taken(track.devices)) {
        // Where the track's output port is among the device's, if it is.
        const auto port = std::ranges::find(device_.midi_outputs, track.midi_output->port,
                                            &MidiOutputPort::name);
        if (port != device_.midi_outputs.end()) {
            node.midi_destination = MidiDestination{
                .port = static_cast<std::int32_t>(port - device_.midi_outputs.begin()),
                .channel = static_cast<std::uint8_t>(track.midi_output->channel - 1),
                .source = track.id};
            node.mpe_output = track.midi_output->mpe;
            const auto at = static_cast<std::size_t>(port - device_.midi_outputs.begin());
            graph_.midi_outputs_[at].used = true;
        }
    }
    for (std::size_t port = 0; port < device_.midi_inputs.size(); ++port) {
        if (device_.midi_inputs[port].track && !track.midi_input.track
            && (!track.midi_input.port || *track.midi_input.port == device_.midi_inputs[port].name)) {
            node.midi_input.ports |= std::uint64_t{1} << port;
        }
    }
    if (track.midi_input.channel) {
        node.midi_input.channel = static_cast<std::uint8_t>(*track.midi_input.channel - 1);
    }
    node.midi_monitor = track.midi_input.monitor;
}

// What each Scene does to the track at `place`, whose clips are in the order of its Slots.
void GraphBuilder::add_slots(const Track& track, std::size_t place)
{
    std::size_t clip = 0;
    for (std::size_t scene = 0; scene < std::min(track.slots.size(), graph_.scenes_.size());
         ++scene) {
        const Slot& slot = track.slots[scene];
        graph_.scenes_[scene].entries.push_back(
            SceneEntry{.track = place,
                       .clip = !slot.empty()    ? clip++
                               : slot.stop_mark ? SceneEntry::stop
                                                : SceneEntry::play_on});
    }
}

void GraphBuilder::finish_scenes()
{
    compile_next_actions(project_, graph_.scenes_);
    for (SceneNode& scene : graph_.scenes_) {
        for (const SceneEntry& entry : scene.entries) {
            if (entry.clip == SceneEntry::stop || entry.clip == SceneEntry::play_on) {
                continue;
            }
            const ClipNode& clip = graph_.tracks_[entry.track].clips[entry.clip];
            if (clip.active) {
                const PlayLength length = play_length(clip, scene.next.times);
                scene.through.ticks = std::max(scene.through.ticks, length.ticks);
                scene.through.frames = std::max(scene.through.frames, length.frames);
            }
        }
    }
}

void GraphBuilder::join_tracks()
{
    for (TrackNode& node : graph_.tracks_) {
        node.output_track =
            node.output.to == WayOut::To::track ? graph_.find(node.output.track) : nullptr;
        node.live = std::ranges::find(from_.live, node.id) != from_.live.end();
    }
}

void GraphBuilder::join_hardware()
{
    for (TrackNode& node : graph_.tracks_) {
        node.chain.for_each_hardware([this](EffectNode& device, PortNotes& notes) {
            const auto sender = std::ranges::find(
                graph_.hardware_senders_, device.id,
                [](const RenderGraph::HardwareSender& each) { return each.way.device; });
            sender->device = &device;
            sender->notes = &notes;
        });
    }
    graph_.hardware_ways_.resize(graph_.hardware_senders_.size());
    const auto sends = [this](EffectNode& device) {
        graph_.hardware_sends_.push_back(device.send.get());
    };
    for (TrackNode& node : graph_.tracks_) {
        node.chain.for_each_send(sends);
    }
    graph_.main_.chain.for_each_send(sends);
}

void GraphBuilder::find_loops()
{
    // Outputs and inputs close none by themselves (TRK-27). The Sends are added one by
    // one, in the order of the tracks, each unless it closes a loop with those and with
    // the Sends before it. Then the sidechains, likewise: one closes a loop rather than a
    // Send. What goes into Main comes back nowhere.
    for (TrackNode& track : graph_.tracks_) {
        for (SendNode& send : track.sends) {
            send.target = graph_.find(send.to);
            send.closes_loop = send.kind != SendNode::Kind::input && send.target != nullptr;
        }
    }
    for (const SendNode::Kind kind : {SendNode::Kind::send, SendNode::Kind::sidechain}) {
        for (TrackNode& track : graph_.tracks_) {
            for (SendNode& send : track.sends) {
                if (send.kind == kind && send.closes_loop) {
                    // A Device can listen to what goes into its own chain, which an
                    // Instrument makes only as that plays.
                    const bool own_input =
                        send.to == track.id && send.is_dry() && !track.chain.has_instrument();
                    send.closes_loop = !own_input && leads_to(send.to, track.id);
                }
            }
        }
    }
}

bool GraphBuilder::leads_to(TrackId from, TrackId to) const
{
    std::vector<TrackId> found{from};
    for (std::size_t n = 0; n < found.size(); ++n) {
        if (found[n] == to) {
            return true;
        }
        const auto add = [&found](TrackId next) {
            if (std::ranges::find(found, next) == found.end()) {
                found.push_back(next);
            }
        };
        const TrackNode& track = *graph_.find(found[n]);
        if (track.output_track != nullptr) {
            add(track.output_track->id);
        }
        for (const SendNode& send : track.sends) {
            if (!send.closes_loop && send.target != nullptr) {
                add(send.to);
            }
        }
        for (const TrackNode* const after : track.followed_by) {
            add(after->id);
        }
    }
    return false;
}

void GraphBuilder::note_taken_tracks()
{
    const auto note = [this](TrackId into) {
        if (TrackNode* const found = graph_.find(into)) {
            found->takes_tracks = true;
        }
    };
    for (const TrackNode& track : graph_.tracks_) {
        if (track.output.to == WayOut::To::track) {
            note(track.output.track);
        }
        for (const SendNode& send : track.sends) {
            if (send.kind != SendNode::Kind::sidechain) {
                note(send.to);
            }
        }
    }
}

// Once every CV level is added. A held test level is raw; otherwise the output is asked for the
// voltage that its calibration turns into the requested one (CV-3).
void GraphBuilder::set_cv_levels()
{
    for (CvLine& line : graph_.cv_lines_) {
        line.sample = line.sample_for(line.volts, line.clipping);
        // A dynamic line tells as it plays: what moves a level may keep it within
        // the span, and a Range mapping sets it aside (MOD-5).
        line.clipping = line.clipping && !line.dynamic;
    }
}

} // namespace evenflow::engine
