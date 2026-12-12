// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Shorthand for tests about the one pitch and gate device a track can have, so
// they need not keep its id. Each throws what Project::change_device() does.

#include <evenflow/engine/project.hpp>

#include <optional>
#include <string>
#include <type_traits>
#include <utility>

namespace evenflow::engine {

// The id of the track's pitch and gate device, or one no Device has.
inline DeviceId pitch_gate_id(const Project& project, TrackId track)
{
    const PitchGateDevice* const device = project.track(track).pitch_gate();
    return device != nullptr ? device->id : DeviceId{};
}

// Changes one of its settings.
template <typename Setting>
void set_pitch_gate(Project& project, TrackId track, Setting PitchGateDevice::* setting,
                    std::type_identity_t<Setting> value)
{
    project.set_device(track, pitch_gate_id(project, track), setting, std::move(value));
}

// Sends one of its voice's outputs to a CV output, or to none.
inline void set_pitch_gate_output(Project& project, TrackId track,
                                  std::optional<std::string> PitchGateVoiceOutputs::* which,
                                  std::optional<std::string> output)
{
    project.change_device<PitchGateDevice>(
        track, pitch_gate_id(project, track),
        [&](PitchGateDevice& device) { device.voices.front().*which = std::move(output); });
}

} // namespace evenflow::engine
