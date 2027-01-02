// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/controller_switches.hpp>

#include <evenflow/app/find.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/input_model.hpp>
#include <evenflow/app/mixer_model.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

using engine::SwitchTarget;
using Kind = SwitchTarget::Kind;

std::string switch_name(const engine::Project& project, const SwitchTarget& target)
{
    switch (target.kind) {
    case Kind::solo: return "Solo";
    case Kind::arm: return "Arm";
    case Kind::cue: return "Cue";
    case Kind::stop: return "Stop";
    case Kind::device: break;
    }
    const engine::Track* const in = project.track_with(target.device);
    return in != nullptr ? device_name(*in->device(target.device)) + " on" : "a Device";
}

} // namespace

std::string ControllerSwitches::follow(std::span<const engine::ControlPress> presses)
{
    std::string said;
    for (const engine::ControlPress& press : presses) {
        const auto& all = session_.project().switch_mappings();
        const auto found = press.mapping
                               ? std::ranges::find(all, *press.mapping, &engine::SwitchMapping::id)
                               : all.end();
        if (found == all.end() || (!found->follows && !press.down)) {
            continue;
        }
        const SwitchTarget target = found->target; // what is done may change the mappings
        const bool on = is_on(target);
        if (found->follows && on == press.down) {
            continue;
        }
        if (std::string one = turn(target, !on); !one.empty()) {
            said = std::move(one);
        }
    }
    return said;
}

std::string ControllerSwitches::turn(const SwitchTarget& target, bool on)
{
    if (!session_.project().has(target)) {
        return {};
    }
    if (target.kind == Kind::device) {
        const engine::TrackId track = session_.project().track_with(target.device)->id;
        return chain_.set_device_enabled({.project = session_.generation(), .track = track},
                                         target.device, on);
    }
    const std::size_t at = *session_.grid().track_position(target.track);
    switch (target.kind) {
    case Kind::solo: session_.mixer().toggle_solo(at, false); break;
    case Kind::arm: return session_.inputs().switch_armed({target.track});
    case Kind::cue:
        if (!session_.mixer().can_cue()) {
            return "Choose a Cue output in the audio settings first.";
        }
        session_.mixer().toggle_cue(at);
        break;
    case Kind::stop: session_.grid().stop(at); break;
    case Kind::device: break;
    }
    return {};
}

bool ControllerSwitches::is_on(const SwitchTarget& target) const
{
    const engine::Project& project = session_.project();
    if (!project.has(target)) {
        return false;
    }
    switch (target.kind) {
    case Kind::solo: return project.track(target.track).mixer.solo;
    case Kind::arm: return engine_.recorder().is_armed(target.track);
    case Kind::cue: return engine_.is_cued(target.track);
    case Kind::stop: return false;
    case Kind::device:
        return engine::switched_on(*project.track_with(target.device)->device(target.device))
            .value_or(false);
    }
    return false;
}

std::string ControllerSwitches::name_of(const SwitchTarget& target) const
{
    const engine::Project& project = session_.project();
    if (!project.has(target)) {
        return "a switch";
    }
    const engine::Track& track = target.kind == Kind::device ? *project.track_with(target.device)
                                                             : project.track(target.track);
    return (track.id == engine::main_track ? "Main" : track.name) + ": "
           + switch_name(project, target);
}

std::vector<ControllerSwitches::Owner> ControllerSwitches::all() const
{
    const engine::Project& project = session_.project();
    std::vector<Owner> owners;
    const auto add = [&](const std::string& name, const engine::Track& track) {
        Owner owner{.name = name, .switches = {}};
        const auto offer = [&](const SwitchTarget& target) {
            if (project.has(target)) {
                owner.switches.push_back({target, switch_name(project, target)});
            }
        };
        for (const Kind kind : {Kind::solo, Kind::arm, Kind::cue, Kind::stop}) {
            offer({.kind = kind, .track = track.id});
        }
        engine::for_each_device(track.devices, [&](const auto& device) {
            offer({.kind = Kind::device, .device = engine::id_of(device)});
        });
        if (!owner.switches.empty()) {
            owners.push_back(std::move(owner));
        }
    };
    for (const engine::Track& track : project.tracks()) {
        add(track.name, track);
    }
    add("Main", project.main());
    return owners;
}

} // namespace evenflow::app
