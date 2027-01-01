// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/voltage_model.hpp>

#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

void VoltageModel::open(const engine::ModulationSource& output,
                        const ModulationModel::Target& target)
{
    target_ = target;
    output_ = output;
    chosen_.reset();
    as_ = moves().empty() ? As::audio : As::lane;
    if (const auto* const armed = session_.recorder().armed_voltage(output)) {
        as_ = armed->as;
        chosen_ = *armed;
    }
}

std::string VoltageModel::title() const
{
    return output_ && session_.project().has(*output_) ? modulation_.name_of(*output_)
                                                       : std::string();
}

std::vector<engine::ModulationDestination> VoltageModel::moves() const
{
    std::vector<engine::ModulationDestination> found;
    for (const engine::ModulationAmount& cable : session_.project().amounts()) {
        if (output_ && cable.source == *output_ && engine::can_be_automated(cable.destination)
            && std::ranges::find(found, cable.destination) == found.end()) {
            found.push_back(cable.destination);
        }
    }
    return found;
}

std::vector<VoltageModel::Into> VoltageModel::all() const
{
    std::vector<Into> found;
    const engine::Project& project = session_.project();
    if (!output_ || !project.has(*output_)) {
        return found;
    }
    const RecordModel::Voltage voltage{.output = *output_, .as = as_, .name = title()};
    if (as_ == As::lane) {
        for (const engine::ModulationDestination& destination : moves()) {
            Into into{.voltage = voltage, .name = modulation_.destination_name(destination)};
            into.voltage.lane = destination;
            found.push_back(std::move(into));
        }
        return found;
    }
    const std::optional<engine::TrackId> own = modulation_.track_owning(*output_);
    for (const engine::Track& track : project.tracks()) {
        const bool fits = as_ == As::clip ? project.can_add_clip_modulation(track.id)
                                          : track.kind == engine::TrackKind::audio;
        if (!fits) {
            continue;
        }
        Into into{.voltage = voltage, .name = track.name};
        into.voltage.track = track.id;
        // Its own clips are the ones that it plays with.
        found.insert(as_ == As::clip && track.id == own ? found.begin() : found.end(),
                     std::move(into));
    }
    return found;
}

std::vector<std::string> VoltageModel::into() const
{
    std::vector<std::string> names;
    for (Into& each : all()) {
        names.push_back(std::move(each.name));
    }
    return names;
}

std::size_t VoltageModel::chosen() const
{
    const std::vector<Into> there = all();
    const auto found = std::ranges::find_if(there, [this](const Into& into) {
        return chosen_ && chosen_->as == as_
               && (as_ == As::lane ? into.voltage.lane == chosen_->lane
                                   : into.voltage.track == chosen_->track);
    });
    return found != there.end() ? static_cast<std::size_t>(found - there.begin()) : 0;
}

void VoltageModel::set_as(As as)
{
    const bool was = armed();
    as_ = as;
    (void)arm_again(was);
}

void VoltageModel::choose(std::size_t into)
{
    std::vector<Into> there = all();
    if (into < there.size()) {
        const bool was = armed();
        chosen_ = std::move(there[into].voltage);
        (void)arm_again(was);
    }
}

std::string VoltageModel::arm_again(bool was)
{
    if (!was || !output_) {
        return {};
    }
    session_.recorder().disarm_voltage(*output_);
    return set_armed(true);
}

std::string VoltageModel::about() const
{
    const bool none = all().empty();
    switch (as_) {
    case As::lane:
        return none ? "It is patched to nothing that a Lane can move."
                    : "The Lane then moves it, and its cables there are taken out.";
    case As::clip:
        return none ? "No track can have another Clip Modulation."
                    : "Into the clips that the track plays; its cables go to a new Clip Modulation.";
    case As::audio: break;
    }
    return none ? "There is no Audio Track to record it onto."
                : "In volts, whatever it does: a CV level plays it back.";
}

bool VoltageModel::armed() const
{
    return output_ && session_.recorder().armed_voltage(*output_) != nullptr;
}

std::string VoltageModel::set_armed(bool armed)
{
    if (!output_) {
        return {};
    }
    if (!armed) {
        session_.recorder().disarm_voltage(*output_);
        return {};
    }
    std::vector<Into> there = all();
    if (there.empty()) {
        return about();
    }
    return session_.recorder().arm_voltage(std::move(there[chosen()].voltage));
}

std::optional<bool> VoltageModel::per_voice() const
{
    const auto* const output = output_ ? std::get_if<engine::ModuleOutput>(&*output_) : nullptr;
    const engine::Modulator* const module =
        output != nullptr ? session_.project().find_modulator(output->module) : nullptr;
    if (module == nullptr || !session_.project().can_be_per_voice(module->id)
        || (!module->per_voice && session_.project().per_voice_refusal(module->id))) {
        return std::nullopt;
    }
    return session_.project().per_voice(module->id);
}

std::string VoltageModel::set_per_voice(bool per_voice)
{
    const auto* const output = output_ ? std::get_if<engine::ModuleOutput>(&*output_) : nullptr;
    return output != nullptr
               ? modulation_.set_per_voice(target_, output->module, per_voice)
               : std::string();
}

std::string VoltageModel::mono() const
{
    for (const engine::ModulationDestination& destination : moves()) {
        if (modulation_.mono(*output_, destination)) {
            return "Its cable to " + modulation_.destination_name(destination)
                   + " is mono: it carries the most recent note.";
        }
    }
    return {};
}

} // namespace evenflow::app
