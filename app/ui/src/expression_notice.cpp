// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/expression_notice.hpp>

#include <algorithm>
#include <variant>

namespace evenflow::app {

namespace {

bool has_curves(const engine::AnyClip& clip)
{
    const engine::MidiClip* const midi = clip.midi();
    return midi != nullptr
           && std::ranges::any_of(midi->notes, [](const engine::MidiNote& note) {
                  return !note.curves.none();
              });
}

bool has_expression(const engine::Track& track, const std::vector<engine::MidiInputPort>& inputs)
{
    const engine::MidiInputSource& from = track.midi_input;
    return (!from.track && from.monitor != engine::InputMonitor::off
            && std::ranges::any_of(inputs,
                                   [&from](const engine::MidiInputPort& input) {
                                       return input.mpe && input.track
                                              && (!from.port || *from.port == input.name);
                                   }))
           || std::ranges::any_of(track.slots,
                                  [](const auto& slot) { return has_curves(slot.clip); })
           || std::ranges::any_of(track.timeline, [](const engine::TimelineClip& each) {
                  return has_curves(each.clip);
              });
}

} // namespace

std::string unexpressed(const engine::Track& track, const engine::PluginHost& plugins,
                        const std::vector<engine::MidiInputPort>& inputs)
{
    if (track.kind != engine::TrackKind::midi) {
        return {};
    }
    bool deaf = false;
    engine::for_each_device(track.devices, [&](const engine::Device& device) {
        const auto* const plugin = std::get_if<engine::PluginDevice>(&device);
        deaf = deaf
               || (plugin != nullptr && plugin->role == engine::PluginRole::instrument
                   && plugins.expression_way(plugin->id) == engine::ExpressionWay::most_recent);
    });
    return deaf && has_expression(track, inputs)
               ? "The Instrument on " + track.name
                     + " takes no expression of single notes: it has that of the latest one."
               : std::string();
}

} // namespace evenflow::app
