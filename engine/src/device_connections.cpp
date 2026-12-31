// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/device_connections.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace evenflow::engine {
namespace {

// Refuses hardware inputs or outputs without a name, or with a name or a channel that is
// another's or a CV output's.
template <typename Hardware, typename Cv>
void require_channels(const std::vector<Hardware>& hardware, const std::vector<Cv>& cv)
{
    std::vector<std::uint32_t> taken;
    for (std::size_t n = 0; n < hardware.size(); ++n) {
        const Hardware& each = hardware[n];
        if (each.name.empty()) {
            throw std::invalid_argument("Engine::connect: a hardware input or output has a name");
        }
        if (std::ranges::count(std::span(hardware).first(n), each.name, &Hardware::name) != 0) {
            throw std::invalid_argument("Engine::connect: a name is used twice");
        }
        const std::optional<std::uint32_t> left = each.left;
        for (const std::optional<std::uint32_t> channel : {left, each.right}) {
            if (!channel) {
                continue;
            }
            if (std::ranges::find(taken, *channel) != taken.end()
                || std::ranges::find(cv, *channel, &Cv::channel) != cv.end()) {
                throw std::invalid_argument("Engine::connect: a channel is another's or CV");
            }
            taken.push_back(*channel);
        }
    }
}

// The same of CV outputs or inputs that cannot be, by themselves.
template <typename Cv>
void require_cv(const std::vector<Cv>& all)
{
    for (std::size_t n = 0; n < all.size(); ++n) {
        const Cv& each = all[n];
        // `!(a && b)` also refuses NaN.
        if (!(each.span_volts > 0.0 && std::isfinite(each.span_volts))) {
            throw std::invalid_argument("Engine::connect: a span is a positive voltage");
        }
        if (!is_valid(each.calibration)) {
            throw std::invalid_argument("Engine::connect: a calibration has a positive gain");
        }
        if (each.name.empty()) {
            throw std::invalid_argument("Engine::connect: a CV output or input has a name");
        }
        for (std::size_t other = 0; other < n; ++other) {
            if (all[other].name == each.name || all[other].channel == each.channel) {
                throw std::invalid_argument("Engine::connect: a name or a channel is used twice");
            }
        }
    }
}

// Refuses MIDI ports without a name, or with the same one.
template <typename Ports, typename NameOf>
void require_port_names(const Ports& ports, NameOf name_of)
{
    for (auto port = ports.begin(); port != ports.end(); ++port) {
        const std::string& name = std::invoke(name_of, *port);
        if (name.empty()) {
            throw std::invalid_argument("Engine::connect: a MIDI port has a name");
        }
        if (std::ranges::find(ports.begin(), port, name, name_of) != port) {
            throw std::invalid_argument("Engine::connect: a name is used twice");
        }
    }
}

template <class Port>
void require_offsets(const std::vector<Port>& ports)
{
    for (const Port& port : ports) {
        if (!(std::abs(port.offset_ms) <= max_midi_offset_ms)) { // NaN is refused too
            throw std::invalid_argument("Engine::connect: an offset is out of range");
        }
    }
}

} // namespace

void check_connections(const DeviceConnections& connections, std::int64_t most_trip_frames)
{
    if (connections.main.left == connections.main.right) {
        throw std::invalid_argument("Engine::connect: Main needs two different outputs");
    }
    if (const auto& cue = connections.cue) {
        if (cue->left == cue->right) {
            throw std::invalid_argument("Engine::connect: the cue output needs two outputs");
        }
        if (connections.main.contains(cue->left) || connections.main.contains(cue->right)) {
            throw std::invalid_argument("Engine::connect: the cue output is one of Main's");
        }
    }
    for (const CvOutput& output : connections.cv_outputs) {
        if (connections.cue && connections.cue->contains(output.channel)) {
            throw std::invalid_argument("Engine::connect: a CV output is one of the cue output's");
        }
        if (connections.main.contains(output.channel)) {
            throw std::invalid_argument("Engine::connect: a CV output is one of Main's");
        }
        if (output.test_volts && !std::isfinite(*output.test_volts)) {
            throw std::invalid_argument("Engine::connect: a test level is a voltage");
        }
        if (!std::ranges::all_of(output.pitch_tables,
                                 [](const PitchTable& table) { return is_valid(table); })) {
            throw std::invalid_argument(
                "Engine::connect: a pitch table has a name and points that rise");
        }
    }
    require_cv(connections.cv_outputs);
    require_channels(connections.hardware_outputs, connections.cv_outputs);
    require_cv(connections.cv_inputs);
    require_channels(connections.hardware_inputs, connections.cv_inputs);
    if (connections.clock
        && (std::ranges::count(CvClockSource::pulse_choices, connections.clock->pulses) == 0
            || !(std::abs(connections.clock->offset_ms) <= max_midi_offset_ms))) {
        throw std::invalid_argument(
            "Engine::connect: a clock has some of the numbers of pulses, and an "
            "offset within limits");
    }
    require_port_names(connections.midi_outputs, &MidiOutputPort::name);
    require_offsets(connections.midi_outputs);
    require_port_names(connections.midi_inputs, &MidiInputPort::name);
    require_offsets(connections.midi_inputs);
    if (connections.midi_inputs.size() > DeviceConnections::max_midi_inputs) {
        throw std::invalid_argument("Engine::connect: too many MIDI input ports");
    }
    if (std::ranges::count(connections.midi_inputs, true, &MidiInputPort::sync) > 1) {
        throw std::invalid_argument("Engine::connect: there is one clock source at most");
    }
    for (const ControlTrigger& trigger : connections.triggers) {
        if (const auto refused = refusal(trigger.port, trigger.control)) {
            throw std::invalid_argument("Engine::connect: " + *refused);
        }
        if (trigger.control.kind == ControlKind::fine_control_change) {
            throw std::invalid_argument("Engine::connect: a control of 14 bits is no button");
        }
    }
    check_outboards(connections.outboards, most_trip_frames, "Engine::connect");
}

std::optional<CvClockInputs> clock_inputs(const DeviceConnections& connections)
{
    const auto named = [&connections](const std::string& name) {
        const auto found = std::ranges::find(connections.cv_inputs, name, &CvInput::name);
        return found != connections.cv_inputs.end() ? std::optional(*found) : std::nullopt;
    };
    std::optional<CvClockInputs> followed;
    if (const auto pulses = connections.clock ? named(connections.clock->clock) : std::nullopt) {
        followed = CvClockInputs{.clock = *pulses,
                                 .reset = named(connections.clock->reset),
                                 .run = named(connections.clock->run),
                                 .source = *connections.clock};
    }
    return followed;
}

} // namespace evenflow::engine
