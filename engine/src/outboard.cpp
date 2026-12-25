// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/outboard.hpp>

#include <set>
#include <stdexcept>

namespace evenflow::engine {

void check_outboards(std::span<const Outboard> outboards, std::int64_t max_trip,
                     const char* where)
{
    const auto check = [where](bool holds, const char* what) {
        if (!holds) {
            throw std::invalid_argument(std::string(where) + ": " + what);
        }
    };
    std::set<std::string> names;
    std::set<std::uint32_t> outputs;
    std::set<std::string> ports;
    std::set<std::uint32_t> inputs;
    for (const Outboard& each : outboards) {
        check(!each.name.empty() && names.insert(each.name).second,
              "an Outboard has a name of its own");
        for (const std::uint32_t output : each.outputs) {
            check(outputs.insert(output).second, "an output is in one Outboard");
        }
        for (const std::string& port : each.midi_outputs) {
            check(ports.insert(port).second, "a MIDI port is in one Outboard");
        }
        for (const std::uint32_t input : each.inputs) {
            check(inputs.insert(input).second, "an input is in one Outboard");
        }
        check(each.trip_frames >= 0 && each.trip_frames <= max_trip,
              "what an Outboard takes is within limits");
    }
}

} // namespace evenflow::engine
