// SPDX-License-Identifier: AGPL-3.0-or-later

#include "graph_builder.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace evenflow::engine {

// What goes to an Outboard leaves so much earlier than Main's sound that what comes back is only
// as late as Main's own chain makes it (LAT-10).
void GraphBuilder::leave_early()
{
    for (const Outboard& outboard : from_.early) {
        const std::size_t ahead =
            static_cast<std::size_t>(outboard.trip_frames) + graph_.main_.chain.latency().reported;
        const auto has = [&outboard](std::uint32_t channel) {
            return std::ranges::count(outboard.outputs, channel) > 0;
        };
        for (CvLine& line : graph_.cv_lines_) {
            line.ahead = has(line.channel) ? ahead : line.ahead;
        }
        for (HardwareNode& output : graph_.hardware_) {
            const bool in_it = has(output.left) || (output.right && has(*output.right));
            output.ahead = in_it ? ahead : output.ahead;
        }
        for (std::size_t n = 0; n < graph_.midi_outputs_.size(); ++n) {
            if (std::ranges::count(outboard.midi_outputs, device_.midi_outputs[n].name) > 0) {
                graph_.midi_outputs_[n].offset -= static_cast<std::int64_t>(ahead); // SYNC-16
            }
        }
        if (from_.click_output >= 0 && has(static_cast<std::uint32_t>(from_.click_output))) {
            graph_.click_ahead_ = ahead;
        }
    }
}

std::size_t GraphBuilder::hardware_ahead(const TrackNode& track) const noexcept
{
    const auto found = std::ranges::find(graph_.hardware_, track.output.channel,
                                         &HardwareNode::left);
    return track.output.to == WayOut::To::hardware && found != graph_.hardware_.end() ? found->ahead : 0;
}

// The ways that its sound, notes and voltages go, for the latency plan.
LatencyRouting GraphBuilder::latency_routing() const
{
    using To = LatencyRouting::Track::To;
    const auto place_of = [this](const TrackNode* track) {
        return static_cast<std::size_t>(track - graph_.tracks_.data());
    };
    LatencyRouting routing;
    routing.main = graph_.main_.chain.latency();
    for (const RenderGraph::MidiOutputNode& port : graph_.midi_outputs_) {
        routing.ports.push_back({.offset = port.offset, .used = port.used});
    }
    routing.early.push_back(static_cast<std::int64_t>(graph_.click_ahead_));
    for (const CvLine& line : graph_.cv_lines_) {
        if (line.dynamic) {
            routing.early.push_back(static_cast<std::int64_t>(line.ahead));
        }
    }
    for (const CvLevelNode& node : graph_.cv_levels_) {
        routing.early.push_back(static_cast<std::int64_t>(graph_.cv_lines_[node.line].ahead)
                                - node.track_delay);
    }
    for (const TrackNode& track : graph_.tracks_) {
        LatencyRouting::Track& way = routing.tracks.emplace_back();
        switch (track.output.to) {
        case WayOut::To::main: way.to = To::main; break;
        case WayOut::To::track:
            way.to = To::track;
            way.track = place_of(track.output_track);
            break;
        case WayOut::To::hardware:
            way.to = To::hardware;
            way.ahead = hardware_ahead(track);
            break;
        case WayOut::To::nowhere: way.to = To::nowhere; break;
        }
        way.chain = track.chain.latency();
        way.own_delay = track.own_delay;
        way.live = track.live;
        way.sounds = track.kind != TrackKind::midi || track.chain.plays_notes();
        for (const TrackNode* const other : {track.notes_to, track.notes_from}) {
            if (other != nullptr) {
                way.with.push_back(place_of(other));
            }
        }
        if (track.midi_destination.port >= 0) {
            way.port = static_cast<std::size_t>(track.midi_destination.port);
        }
        for (const TrackNode::CvLane& lane : track.cv_lanes) {
            way.voltages.push_back({.ahead = graph_.cv_lines_[lane.line].ahead,
                                    .of_notes = lane.of_notes,
                                    .at_once = lane.at_once,
                                    .of_sound = lane.of_sound});
        }
        for (const SendNode& send : track.sends) {
            LatencyRouting::Send& sent = way.sends.emplace_back();
            if (send.target != nullptr) {
                sent.to = place_of(send.target);
            }
            sent.only_listens = send.kind == SendNode::Kind::sidechain;
            sent.closes_loop = send.closes_loop;
            sent.tap = send.latency_to_tap(track.chain);
            if (sent.only_listens) {
                const Chain& chain = send.target != nullptr ? send.target->chain : graph_.main_.chain;
                sent.before_listener = chain.latency_before(send.listener).running;
            }
        }
    }
    return routing;
}

// How long the sound of the track at `place` takes from its strip to Main's output (CUE-4): what
// each Group on the way takes, and Main. One that does not go there is as late as Main is.
std::size_t GraphBuilder::rest_of_way(const LatencyPlan& plan, std::size_t place) const
{
    std::size_t takes = 0;
    const TrackNode* track = &graph_.tracks_[place];
    for (; track->output.to == WayOut::To::track; track = track->output_track) {
        const LatencyPlan::Track& next =
            plan.tracks[static_cast<std::size_t>(track->output_track - graph_.tracks_.data())];
        takes += next.leaves - std::min(next.leaves, next.starts);
    }
    if (track->output.to == WayOut::To::main) {
        return takes + plan.total - plan.main_starts;
    }
    const std::size_t arrives =
        plan.tracks[static_cast<std::size_t>(track - graph_.tracks_.data())].arrives;
    return takes + plan.total - std::min(plan.total, arrives);
}

void GraphBuilder::compensate_latency()
{
    const LatencyPlan plan = plan_latency(latency_routing());
    graph_.latency_ = plan.total;
    graph_.main_.input_latency = plan.main_starts;
    for (std::size_t n = 0; n < graph_.midi_outputs_.size(); ++n) {
        graph_.midi_outputs_[n].delay = plan.ports[n];
    }
    // Going from_.live and back, a track's delays change by no more than this, and what has gone
    // through is kept for as long, so that there is no gap (LAT-8).
    const std::size_t room = graph_.latency_;
    for (std::size_t n = 0; n < graph_.tracks_.size(); ++n) {
        TrackNode& track = graph_.tracks_[n];
        const LatencyPlan::Track& planned = plan.tracks[n];
        track.input_latency = planned.starts;
        track.output_latency = planned.arrives;
        if (track.kind == TrackKind::audio) {
            track.clip_delay.prepare(planned.starts, room);
        }
        track.delay.prepare(planned.waits, room);
        // Its strip comes after the delay, and a plugin's parameters act on what
        // goes into it.
        for (const DestinationValues::Index strip : {track.volume, track.pan, track.mute}) {
            graph_.destinations_.set_lateness(strip, planned.leaves);
        }
        if (track.crossfader) {
            graph_.destinations_.set_lateness(*track.crossfader, planned.leaves);
        }
        track.strip_lateness = planned.leaves;
        for (std::size_t s = 0; s < track.sends.size(); ++s) {
            SendNode& send = track.sends[s];
            send.delay.prepare(planned.sends[s].waits, room);
            if (send.kind == SendNode::Kind::send) {
                graph_.destinations_.set_lateness(send.level, planned.sends[s].arrives);
            }
            if (send.uses_strip()) {
                for (const DestinationValues::Index reading : send.strip_readings) {
                    graph_.destinations_.set_lateness(reading, planned.sends[s].arrives);
                }
                if (send.crossfader) {
                    graph_.destinations_.set_lateness(*send.crossfader, planned.sends[s].arrives);
                }
            }
        }
        for (std::size_t lane = 0; lane < track.cv_lanes.size(); ++lane) {
            track.cv_lanes[lane].delay.prepare(planned.voltages[lane]);
        }
        track.chain.set_lateness(graph_.destinations_, track.input_latency);
        if (track.late_notes) { // with those of its clips (LAT-8)
            for (const LateNotes::Made& made : track.late_notes->made) {
                graph_.destinations_.set_notes_lateness(made.notes, track.input_latency);
            }
        }
        for (const std::unique_ptr<PitchGateNode>& device : track.pitch_gates) {
            for (const PitchGateNode::Rendered& voice : device->rendered) {
                graph_.destinations_.set_lateness(voice.added_pitch, track.input_latency);
            }
        }
        for (const auto& heard : graph_.heard_notes_) { // so in the Layers of the track
            const bool in_it =
                std::ranges::any_of(heard->instruments, [&track](const TrackInstrument& each) {
                    return each.track == track.id;
                });
            for (const HeardNotes::From& from : heard->from) {
                if (in_it && from.track == nullptr) {
                    graph_.destinations_.set_notes_lateness(from.made, track.input_latency);
                }
            }
        }
    }
    graph_.has_cue_ = device_.cue.has_value();
    if (graph_.has_cue_) {
        for (std::size_t n = 0; n < graph_.tracks_.size(); ++n) {
            graph_.tracks_[n].cue.delay.prepare(rest_of_way(plan, n), room);
        }
    }
    graph_.main_.delay.prepare(plan.main_waits);
    graph_.main_.chain.set_lateness(graph_.destinations_, graph_.main_.input_latency);
    graph_.destinations_.set_lateness(graph_.main_.volume, graph_.latency_);
    graph_.destinations_.set_lateness(graph_.main_.crossfader, graph_.latency_);
    graph_.click_delay_.prepare(graph_.latency_ - graph_.click_ahead_);
    for (const CvLevelNode& node : graph_.cv_levels_) {
        graph_.destinations_.set_lateness(
            node.level, plan.voltage_waits(graph_.cv_lines_[node.line].ahead, node.track_delay));
    }
    for (const TrackNode& track : graph_.tracks_) {
        if (track.midi_destination.port < 0) {
            continue;
        }
        // Its notes have waited for some of what the port waits.
        const std::int64_t further = track.own_delay - static_cast<std::int64_t>(track.input_latency);
        if (further != 0) {
            graph_.midi_source_delays_.push_back(
                {.source = static_cast<std::uint32_t>(track.id), .frames = further});
        }
    }
    for (const RenderGraph::HardwareSender& each : graph_.hardware_senders_) {
        // One without an input plays with Main's sound, as a track that sends to the port does.
        const auto waits = static_cast<std::int64_t>(graph_.midi_outputs_[each.way.port].delay);
        const TrackNode& track = *graph_.find(each.track);
        graph_.midi_source_delays_.push_back(
            {.source = each.way.source(),
             .frames = each.in_time ? -waits
                                    : track.own_delay
                                          - static_cast<std::int64_t>(track.input_latency)});
    }
    // The lines that are dynamic by now are those that devices send to.
    for (CvLine& line : graph_.cv_lines_) {
        if (line.dynamic) {
            line.delay.prepare(graph_.latency_ - line.ahead);
        }
    }
}

} // namespace evenflow::engine
