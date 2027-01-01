// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_ports.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/project.hpp>

#include <string>
#include <vector>

namespace evenflow::app {

// That the track's Instrument takes no expression of single notes, in words (MPE-5): empty if
// it does, or if the track has none, in its clips or from an input among `inputs` that is set
// to MPE and that it listens to.
[[nodiscard]] std::string unexpressed(const engine::Track& track,
                                      const engine::PluginHost& plugins,
                                      const std::vector<engine::MidiInputPort>& inputs);

} // namespace evenflow::app
