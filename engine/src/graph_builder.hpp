// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Builds the render graph of a Project (ADR 0007). The graph itself (render_graph.hpp) only
// plays. One source file for each concern:
//   graph_builder.cpp     what there is, and in which order it comes: ports, tracks, Sends, Scenes
//   clip_nodes.cpp        the clips of a track, which need nothing of the graph
//   graph_devices.cpp     Devices, in chains, Stacks and on CV lines
//   graph_notes.cpp       where notes go from and to
//   graph_latency.cpp     what the latency plan (latency_plan.hpp) has to know, and what it says
//   graph_modulation.cpp  Sources, Amounts, lanes, followers, and when each has to be known
// UI thread; allocates. Internal.

#include <evenflow/engine/device_connections.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/project.hpp>

#include "clip_nodes.hpp"
#include "render_graph.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::engine {

// Gives the instance that plays a plugin in a chain, or null if it cannot play,
// or says it is still loading (PluginHost::resolve()).
using PluginResolver = std::function<ResolvedPlugin(const PluginDevice&)>;

// What a graph is built from. All of it has to last only until it is built.
struct GraphSources {
    const Project& project;
    // The ports' offsets, and the delays of tracks, are in frames at `sample_rate`. What names
    // a part of the device that is not there is silent, or at 0 V (TRK-22, TRK-32, CV-39).
    const DeviceConnections& device;
    double sample_rate = 0.0;
    // Those of its Outboards whose outputs and ports leave early (LAT-10), as does the
    // metronome's click if `click_output` is one of them.
    std::span<const Outboard> early{};
    std::int32_t click_output = -1;
    AudioSelector select{};
    PluginResolver resolve{};       // none: every plugin is missing
    StretcherSelector stretchers{}; // none: clips in Smooth play with Tape
    // A hand may take these over though nothing drives them.
    std::span<const ModulationDestination> by_hand{};
    std::span<const std::shared_ptr<SlotRecording>> recordings{};
    std::span<const TrackId> live{}; // the tracks that are played live (LAT-8)
};

[[nodiscard]] std::unique_ptr<RenderGraph> build_graph(const GraphSources& from);

class GraphBuilder {
public:
    explicit GraphBuilder(const GraphSources& from);
    [[nodiscard]] std::unique_ptr<RenderGraph> build();

private:
    class TrackDevices;

    // ---- What there is (graph_builder.cpp)
    void add_song();
    void add_ports();
    void add_pads();
    void add_cv_lines();
    void add_track(const Track& track, TrackNode& node);
    // Its Sends, what Audio Tracks take in from it, and the Devices that listen to it.
    void add_sends(const Track& track, TrackNode& node);
    void add_midi(const Track& track, TrackNode& node);
    void add_slots(const Track& track, std::size_t place);
    void finish_scenes();
    [[nodiscard]] WayOut way_out(const Track& track, const TrackNode* group) const;
    // Once all tracks are there: an Audio Track can come after what goes into it.
    void join_tracks();
    void join_hardware();
    // Finds the Sends that close a loop of Returns (SEND-6), and the sidechains that close
    // one (SIDE-5).
    void find_loops();
    // Whether what goes into the Return `from` goes on into `to`, by the Sends that
    // close no loop.
    [[nodiscard]] bool leads_to(TrackId from, TrackId to) const;
    // Sets TrackNode::takes_tracks.
    void note_taken_tracks();
    void set_cv_levels();
    [[nodiscard]] std::int64_t frames_of(double milliseconds) const;

    // ---- Devices (graph_devices.cpp)
    void add_devices(const Track& track, TrackNode& node);
    void add_main_devices(const std::vector<Device>& devices, Chain& into);
    void add_cv_lanes(TrackNode& node);
    // A Stack's node, with its Layers' strips and empty chains for their devices.
    [[nodiscard]] StackNode stack_node(const StackDevice& device);
    [[nodiscard]] HardwareLink hardware_link(const EffectDevice& device, const Device& sends) const;
    [[nodiscard]] ResolvedPlugin resolved(const PluginDevice& device) const;
    // The CV line a device's output is, or no_line if it names none of the audio device's CV
    // outputs: what the device sends there is then not sent.
    [[nodiscard]] std::ptrdiff_t line_of(const std::optional<std::string>& name) const;
    // The same for a device that changes the voltage as it plays.
    std::ptrdiff_t dynamic_line_of(const std::optional<std::string>& name);

    // ---- Notes (graph_notes.cpp)
    // Finds the tracks whose notes come late, and makes the Destinations that CV is patched to.
    void link_late_notes();
    // The same for Layers and modules, and then where their notes go.
    void link_heard_notes();
    void link_layers(HeardNotes& notes);
    // The MIDI effects of a Layer of the track, the last of `layers`, to be filled, inside those
    // of `outside` if not null; and what is behind each.
    LayerNotes& layer_notes(TrackNode& node, const std::vector<NoteZones>& through,
                            const std::vector<LayerId>& layers, LayerNotes* outside);
    void link_layer_notes();
    // Whether a way through `layers`, from the one at `from` on, leads through MIDI effects.
    [[nodiscard]] bool past_effects(const std::vector<LayerId>& layers, std::size_t from,
                                    std::size_t to) const;
    // Finds the tracks that notes go to and come from (TRK-26), and in which order the
    // tracks play theirs.
    void route_notes();

    // ---- Latency (graph_latency.cpp)
    void leave_early();
    // Of the one that the track goes to; 0 if it is not ahead.
    [[nodiscard]] std::size_t hardware_ahead(const TrackNode& track) const noexcept;
    [[nodiscard]] LatencyRouting latency_routing() const;
    // Works out the latency to compensate, gives every path its delay, and tells
    // the modulation how late the audio is at each Destination (MOD-14).
    [[nodiscard]] DestinationValues::Index crossfader_for(TrackId track, std::uint64_t reading);
    [[nodiscard]] std::size_t rest_of_way(const LatencyPlan& plan, std::size_t place) const;
    void compensate_latency();

    // ---- Modulation (graph_modulation.cpp)
    void add_sources();
    void add_modulator(const Modulator& modulator, std::optional<TrackId> owner);
    void add_macros(const Track& track);
    void add_note_value(const NoteValueSource& value);
    void add_launches(const LaunchSource& launches);
    [[nodiscard]] std::vector<ModulationAmount> add_hardware_cv_outs();
    void connect_amounts(const std::vector<ModulationAmount>& to_cv_outs);
    void link_clips();
    // Tells the modulation where each Destination is used.
    void set_uses();
    // Puts the tracks that the followers move after those they listen to, and gives them their
    // wait points (FOL-7).
    void wire_followers();

    const GraphSources& from_;
    const Project& project_;
    const DeviceConnections& device_;
    std::unique_ptr<RenderGraph> made_;
    RenderGraph& graph_;
    // All that drives something: a plugin's parameter is a Destination only where something
    // moves it.
    std::vector<AutomationLane> curves_;
    // Each with the track it is on, if any.
    std::vector<std::pair<DestinationValues::SourceIndex, std::optional<TrackId>>> followers_;
};

} // namespace evenflow::engine
