// SPDX-License-Identifier: AGPL-3.0-or-later

#include "graph_builder.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace evenflow::engine {

// Compiles the Devices of a track, in order, into its chain, or a Layer's (STK-1). Every kind is
// compiled here: one that is missing does not build.
class GraphBuilder::TrackDevices {
public:
    // A MIDI Track without an Instrument has no audio to put through an effect.
    TrackDevices(GraphBuilder& of, TrackNode& node, bool has_audio)
        : of_(of), node_(node), has_audio_(has_audio), into_(&node.chain)
    {
    }

    void add_all(const std::vector<Device>& devices)
    {
        for (const Device& device : devices) {
            std::visit([this](const auto& each) { add(each); }, device);
        }
    }

private:
    void add(const PluginDevice& device);
    void add_sender(const EffectDevice& device);
    void add(const EffectDevice& device);
    void add(const PitchGateDevice& device);
    void add(const CvLevelDevice& device);
    void add(const ClockDevice& device);
    void add(const StackDevice& device);

    GraphBuilder& of_;
    TrackNode& node_;
    bool has_audio_;
    Chain* into_;
    // The zones of the Layers it is in, the outermost first (STK-20).
    std::vector<NoteZones> through_;
    std::vector<LayerId> layers_;
    // Those of them that a Layer Selector may keep from playing (STK-22).
    std::vector<LayerChoice> choices_;
    // The MIDI effects of the innermost Layer that has some.
    LayerNotes* behind_ = nullptr;
};

void GraphBuilder::TrackDevices::add(const PluginDevice& device)
{
    if (has_audio_) {
        into_->add(device, of_.resolved(device), of_.project_.amounts(), of_.curves_,
                   of_.graph_.destinations_);
    }
}

// Its notes go to a port (HWD-1), if the device has that.
void GraphBuilder::TrackDevices::add_sender(const EffectDevice& device)
{
    const auto port = std::ranges::find(of_.device_.midi_outputs, device.cables.midi_port.value_or(""),
                                        &MidiOutputPort::name);
    if (!effect_type(device.effect).instrument || port == of_.device_.midi_outputs.end()) {
        return;
    }
    into_->send_notes();
    const auto place = static_cast<std::size_t>(port - of_.device_.midi_outputs.begin());
    of_.graph_.midi_outputs_[place].used = true;
    of_.graph_.hardware_senders_.push_back(
        {.way = {.device = device.id,
                 .port = place,
                 .channel = static_cast<std::uint8_t>(device.cables.channel - 1)},
         .track = node_.id,
         .in_time = device.cables.input.has_value()});
}

void GraphBuilder::TrackDevices::add(const EffectDevice& device)
{
    if (effect_type(device.effect).notes) {
        // They stand first in their Layer: so those are its own.
        if (layers_.empty() && node_.note_effects.empty()) {
            node_.notes_before.prepare();
        }
        (layers_.empty() ? node_.note_effects : behind_->effects)
            .add(device, of_.graph_.destinations_);
        return;
    }
    if (has_audio_) {
        into_->add(device, of_.from_.sample_rate, of_.graph_.destinations_,
                   of_.hardware_link(device, device));
        add_sender(device);
    }
}

// It plays the track's notes in place of a plugin Instrument (CV-10).
void GraphBuilder::TrackDevices::add(const PitchGateDevice& device)
{
    if (device.audio_input && has_audio_) {
        into_->add(audio_input_of(device), of_.from_.sample_rate, of_.graph_.destinations_,
                  of_.hardware_link(audio_input_of(device), device));
    }
    node_.pitch_gates.push_back(std::make_unique<PitchGateNode>(device));
    PitchGateNode& pitch_gate = *node_.pitch_gates.back();
    pitch_gate.choices = choices_;
    // In a Layer, which others than its track may play too, they come in order there.
    if (!layers_.empty()) {
        pitch_gate.waiting.prepare();
    }
    node_.pitch_gate_voices.push_back(
        {.voices = &pitch_gate.voices,
         .through = through_,
         .waiting = layers_.empty() ? nullptr : &pitch_gate.waiting,
         .layers = layers_});
    DestinationValues::Needs selectors;
    for (const LayerChoice& choice : choices_) {
        selectors.values.push_back(choice.selector);
    }
    if (node_.late_notes) {
        pitch_gate.late.push_back(node_.late_notes.get());
        selectors.add(node_.late_notes->needs);
    }
    if (behind_ != nullptr && !behind_->needs.empty()) {
        pitch_gate.late.push_back(behind_);
        selectors.add(behind_->needs);
    }
    for (const auto& heard : of_.graph_.heard_notes_) {
        const auto* const layer = std::get_if<LayerId>(&heard->input);
        if (layer != nullptr && !heard->needs.empty()
            && std::ranges::count(layers_, *layer) > 0) {
            pitch_gate.late.push_back(heard.get());
            selectors.add(heard->needs);
        }
    }
    for (const PitchGateVoiceOutputs& voice : device.voices) {
        pitch_gate.lines.push_back({.pitch = of_.dynamic_line_of(voice.pitch),
                                    .gate = of_.dynamic_line_of(voice.gate),
                                    .velocity = of_.dynamic_line_of(voice.velocity),
                                    .pressure = of_.dynamic_line_of(voice.pressure),
                                    .slide = of_.dynamic_line_of(voice.slide)});
        PitchTable& table = pitch_gate.tables.emplace_back();
        if (const std::ptrdiff_t line = pitch_gate.lines.back().pitch;
            line != PitchGateNode::no_line && voice.pitch_table) {
            const auto& all = of_.device_.cv_outputs[static_cast<std::size_t>(line)].pitch_tables;
            const auto found =
                std::ranges::find(all, *voice.pitch_table, &PitchTable::name);
            if (found != all.end()) {
                table = *found;
            }
        }
        const std::size_t v = pitch_gate.rendered.size();
        const auto source = [&](VoiceOutput output) {
            const VoiceSource from{.device = device.id, .voice = v, .output = output};
            return selectors.empty()
                       ? of_.graph_.destinations_.add_source(from)
                       : of_.graph_.destinations_.add_source(from, selectors, pitch_gate);
        };
        PitchGateNode::Rendered rendered;
        rendered.pitch_source = source(VoiceOutput::pitch);
        rendered.gate_source = source(VoiceOutput::gate);
        rendered.velocity_source = source(VoiceOutput::velocity);
        rendered.added_pitch = of_.graph_.destinations_.add(VoicePitchDestination{device.id, v},
                                                 DestinationRange::voice_pitch());
        pitch_gate.rendered.push_back(std::move(rendered));
    }
}

// Those aimed at one output add their voltages, on any track (CV-20): clamped once, after the
// sum.
void GraphBuilder::TrackDevices::add(const CvLevelDevice& device)
{
    const std::ptrdiff_t found = of_.line_of(device.output);
    if (found == PitchGateNode::no_line) {
        return;
    }
    const auto index = static_cast<std::size_t>(found);
    CvLine& line = of_.graph_.cv_lines_[index];
    line.volts += device.level_volts;
    if (device.plays_sound) {
        line.dynamic = true;
        if (std::ranges::find(node_.sound_lines, index) == node_.sound_lines.end()) {
            node_.sound_lines.push_back(index);
        }
    }
    const DestinationValues::Index level = of_.graph_.destinations_.add(
        CvLevelDestination{device.id}, DestinationRange::cv_level(line.span_volts));
    of_.graph_.destinations_.set_base(level, device.level_volts);
    of_.graph_.cv_levels_.push_back(
        {.id = device.id, .line = index, .level = level, .track_delay = node_.own_delay});
}

void GraphBuilder::TrackDevices::add(const ClockDevice& device)
{
    node_.clocks.push_back(ClockNode{.id = device.id, .settings = device});
    ClockNode& clock = node_.clocks.back();
    clock.line = of_.dynamic_line_of(device.output);
    clock.reset_line = of_.dynamic_line_of(device.reset_output);
    clock.run_line = of_.dynamic_line_of(device.run_output);
}

void GraphBuilder::TrackDevices::add(const StackDevice& device)
{
    Chain* const outer = into_;
    StackNode stack = of_.stack_node(device);
    for (std::size_t l = 0; l < device.layers.size(); ++l) {
        into_ = &stack.layers[l]->chain;
        through_.push_back(device.layers[l].zones);
        layers_.push_back(device.layers[l].id);
        const bool limited = device.layers[l].selector != NoteZone{};
        if (limited) {
            choices_.push_back(
                {.selector = stack.selector, .zone = device.layers[l].selector});
        }
        into_->choose_by(choices_);
        LayerNotes* const outside = behind_;
        if (instrument_place(device.layers[l].devices) > 0) {
            behind_ = &of_.layer_notes(node_, through_, layers_, outside);
        }
        add_all(device.layers[l].devices);
        behind_ = outside;
        through_.pop_back();
        layers_.pop_back();
        if (limited) {
            choices_.pop_back();
        }
    }
    into_ = outer;
    if (has_audio_) {
        into_->add(std::move(stack));
    }
}

void GraphBuilder::add_devices(const Track& track, TrackNode& node)
{
    TrackDevices(*this, node, track.has_sound()).add_all(track.devices);
}

// The lines its devices send to: its clocks through a lane of its own if it has a delay (TRK-30),
// and what its notes make always, as those may wait before the device (LAT-8).
void GraphBuilder::add_cv_lanes(TrackNode& node)
{
    const auto add_lane = [&](std::ptrdiff_t line, bool of_notes, bool at_once = false) {
        if (line == PitchGateNode::no_line || (!of_notes && node.own_delay == 0)
            || std::ranges::any_of(node.cv_lanes, [&](const TrackNode::CvLane& lane) {
                   return lane.line == static_cast<std::size_t>(line)
                          && lane.of_notes == of_notes && lane.at_once == at_once
                          && !lane.of_sound;
               })) {
            return;
        }
        const auto index = static_cast<std::size_t>(line);
        node.cv_lanes.push_back({.line = index,
                                 .of_notes = of_notes,
                                 .at_once = at_once,
                                 .channel = graph_.cv_lines_[index].channel,
                                 .scratch = {},
                                 .delay = {}});
    };
    for (const std::size_t line : node.sound_lines) {
        node.cv_lanes.push_back({.line = line,
                                 .of_sound = true,
                                 .channel = graph_.cv_lines_[line].channel,
                                 .scratch = {},
                                 .delay = {}});
    }
    for (const ClockNode& clock : node.clocks) {
        for (const std::ptrdiff_t line : {clock.line, clock.reset_line, clock.run_line}) {
            add_lane(line, false);
        }
    }
    for (const std::unique_ptr<PitchGateNode>& device : node.pitch_gates) {
        for (const PitchGateNode::VoiceLines& lines : device->lines) {
            for (const std::ptrdiff_t line : {lines.pitch, lines.gate, lines.velocity}) {
                add_lane(line, true, device->settings.audio_input.has_value());
            }
        }
    }
}

// Where a Hardware Device is joined, and how long the way there and back is. The way of an
// Outboard that has its output is that one's (HWD-10).
HardwareLink GraphBuilder::hardware_link(const EffectDevice& device, const Device& sends) const
{
    HardwareLink link;
    const EffectType& type = effect_type(device.effect);
    // An effect is nowhere without both.
    if (!type.hardware || !device.cables.input
        || (!type.instrument && !device.cables.output)) {
        return link;
    }
    if (const auto output = std::ranges::find(device_.hardware_outputs,
                                              device.cables.output.value_or(""),
                                              &HardwareOutput::name);
        output != device_.hardware_outputs.end()) {
        link.output = InputChannels{.left = output->left, .right = output->right};
    }
    std::int64_t trip = 0;
    if (const auto input =
            std::ranges::find(device_.hardware_inputs, *device.cables.input, &HardwareInput::name);
        input != device_.hardware_inputs.end()) {
        link.input = InputChannels{.left = input->left, .right = input->right};
        trip = input->trip_frames;
    } else {
        // While it is not there, as late as any is (HWD-11).
        for (const HardwareInput& each : device_.hardware_inputs) {
            trip = std::max(trip, each.trip_frames);
        }
    }
    trip += std::llround(device.values[*type.setting("time")] * from_.sample_rate / 1000.0);
    if (const Outboard* const of = outboard_of(sends, device_.outboards, device_.cv_outputs,
                                               device_.hardware_outputs)) {
        trip = of->trip_frames;
    }
    link.latency = static_cast<std::size_t>(std::max<std::int64_t>(0, trip));
    return link;
}

std::ptrdiff_t GraphBuilder::line_of(const std::optional<std::string>& name) const
{
    const auto found = name ? std::ranges::find(device_.cv_outputs, *name, &CvOutput::name)
                            : device_.cv_outputs.end();
    return found == device_.cv_outputs.end() ? PitchGateNode::no_line
                                     : static_cast<std::ptrdiff_t>(found - device_.cv_outputs.begin());
}

std::ptrdiff_t GraphBuilder::dynamic_line_of(const std::optional<std::string>& name)
{
    const std::ptrdiff_t line = line_of(name);
    if (line != PitchGateNode::no_line) {
        graph_.cv_lines_[static_cast<std::size_t>(line)].dynamic = true;
    }
    return line;
}

ResolvedPlugin GraphBuilder::resolved(const PluginDevice& device) const
{
    return from_.resolve ? from_.resolve(device) : ResolvedPlugin{};
}

// Main has plugins, effects and Stacks of those only.
void GraphBuilder::add_main_devices(const std::vector<Device>& devices, Chain& into)
{
    for (const Device& device : devices) {
        if (const auto* const plugin = std::get_if<PluginDevice>(&device)) {
            into.add(*plugin, resolved(*plugin), project_.amounts(), curves_, graph_.destinations_);
        } else if (const auto* const effect = std::get_if<EffectDevice>(&device)) {
            into.add(*effect, from_.sample_rate, graph_.destinations_,
                     hardware_link(*effect, *effect));
        } else if (const auto* const stack = std::get_if<StackDevice>(&device)) {
            StackNode node = stack_node(*stack);
            for (std::size_t l = 0; l < stack->layers.size(); ++l) {
                add_main_devices(stack->layers[l].devices, node.layers[l]->chain);
            }
            into.add(std::move(node));
        }
    }
}

StackNode GraphBuilder::stack_node(const StackDevice& device)
{
    StackNode stack;
    stack.id = device.id;
    stack.enabled = device.enabled;
    stack.is_instrument = device.role == StackRole::instrument;
    stack.meter_slot_frames = LevelMeter::slot_frames_for(from_.sample_rate);
    stack.rest_after =
        static_cast<std::size_t>(std::llround(from_.sample_rate * StackNode::rest_after_seconds));
    stack.selector = graph_.destinations_.add(LayerSelectorDestination{device.id},
                                       DestinationRange::layer_selector());
    stack.selector_value = std::make_unique<std::atomic<double>>(device.selector);
    graph_.destinations_.set_base(stack.selector, device.selector);
    for (const Layer& layer : device.layers) {
        auto node = std::make_unique<LayerNode>();
        node->id = layer.id;
        node->zones = layer.zones;
        node->selector = layer.selector;
        const auto setting = [&](LayerSetting which, const DestinationRange& range) {
            return graph_.destinations_.add(LayerSettingDestination{layer.id, which}, range);
        };
        node->volume = setting(LayerSetting::volume, DestinationRange::volume());
        node->pan = setting(LayerSetting::pan, DestinationRange::pan());
        node->mute = setting(LayerSetting::mute, DestinationRange::mute());
        node->strip.follow(graph_.destinations_, node->volume, node->pan, node->mute,
                           StripGains::Pan::balance);
        node->gain.store(db_to_gain(layer.strip.volume_db), std::memory_order_relaxed);
        node->pan_value.store(layer.strip.pan, std::memory_order_relaxed);
        node->muted.store(layer.strip.mute, std::memory_order_relaxed);
        node->solo.store(layer.strip.solo, std::memory_order_relaxed);
        graph_.destinations_.set_base(node->volume, db_to_gain(layer.strip.volume_db));
        graph_.destinations_.set_base(node->pan, layer.strip.pan);
        graph_.destinations_.set_base(node->mute, layer.strip.mute ? 1.0 : 0.0);
        stack.layers.push_back(std::move(node));
    }
    return stack;
}

} // namespace evenflow::engine
