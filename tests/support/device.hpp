// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Changes one part of what an Engine's device has, and leaves the others as they are: most
// tests are about one of them. Each throws as Engine::connect() does.

#include <evenflow/engine/engine.hpp>

#include <optional>
#include <utility>
#include <vector>

namespace evenflow::test {

inline void set_outputs(engine::Engine& engine, const engine::MainOutputs& main,
                        std::vector<engine::CvOutput> cv,
                        std::vector<engine::HardwareOutput> hardware = {})
{
    engine::DeviceConnections device = engine.connections();
    device.main = main;
    device.cv_outputs = std::move(cv);
    device.hardware_outputs = std::move(hardware);
    engine.connect(std::move(device));
}

inline void set_cv_outputs(engine::Engine& engine, std::vector<engine::CvOutput> outputs)
{
    engine::DeviceConnections device = engine.connections();
    device.cv_outputs = std::move(outputs);
    engine.connect(std::move(device));
}

inline void set_hardware_inputs(engine::Engine& engine, std::vector<engine::HardwareInput> inputs,
                                std::vector<engine::CvInput> cv = {},
                                std::optional<engine::CvClockSource> clock = {})
{
    engine::DeviceConnections device = engine.connections();
    device.hardware_inputs = std::move(inputs);
    device.cv_inputs = std::move(cv);
    device.clock = std::move(clock);
    engine.connect(std::move(device));
}

inline void set_midi_outputs(engine::Engine& engine, std::vector<engine::MidiOutputPort> ports)
{
    engine::DeviceConnections device = engine.connections();
    device.midi_outputs = std::move(ports);
    engine.connect(std::move(device));
}

inline void set_midi_inputs(engine::Engine& engine, std::vector<engine::MidiInputPort> ports)
{
    engine::DeviceConnections device = engine.connections();
    device.midi_inputs = std::move(ports);
    engine.connect(std::move(device));
}

inline void set_outboards(engine::Engine& engine, std::vector<engine::Outboard> outboards)
{
    engine::DeviceConnections device = engine.connections();
    device.outboards = std::move(outboards);
    engine.connect(std::move(device));
}

} // namespace evenflow::test
