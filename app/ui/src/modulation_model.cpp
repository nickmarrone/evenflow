// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/modulation_model.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <utility>
#include <variant>

namespace evenflow::app {

namespace {

const char* const track_gone = "That track is no longer in the Project.";
const char* const device_gone = "That device is no longer in the Project.";
const char* const lfo_gone = "That LFO is no longer in the Project.";
const char* const amount_gone = "That mapping is no longer in the Project.";
const char* const could_not = "That could not be done.";

const engine::Track* track_of(const engine::Project& project, engine::TrackId id)
{
    const auto& tracks = project.tracks();
    const auto found = std::ranges::find(tracks, id, &engine::Track::id);
    return found == tracks.end() ? nullptr : &*found;
}

std::string destination_name(const engine::Project& project,
                             const engine::ModulationDestination& destination)
{
    if (const auto* volume = std::get_if<engine::TrackVolumeDestination>(&destination)) {
        const engine::Track* track = track_of(project, volume->track);
        return (track != nullptr ? track->name : std::string("?")) + ": Volume";
    }
    if (const auto* level = std::get_if<engine::CvLevelDestination>(&destination)) {
        for (const engine::Track& track : project.tracks()) {
            for (const auto* const device : track.devices_of<engine::CvLevelDevice>()) {
                if (device->id == level->device) {
                    // The output tells a track's CV level devices apart.
                    return track.name + ": CV level"
                           + (device->output ? " (" + *device->output + ")" : std::string());
                }
            }
        }
    }
    return "?";
}

} // namespace

ModulationModel::ModulationModel(ProjectSession& session) : session_(session) {}

const engine::Track* ModulationModel::find(const Target& target) const
{
    if (target.project != session_.generation()) {
        return nullptr;
    }
    return track_of(session_.project(), target.track);
}

const engine::Lfo* ModulationModel::lfo(const Picked& picked) const
{
    if (picked.project != session_.generation()) {
        return nullptr;
    }
    for (const engine::Track& track : session_.project().tracks()) {
        const auto found = std::ranges::find(track.modulators, picked.lfo, &engine::Lfo::id);
        if (found != track.modulators.end()) {
            return &*found;
        }
    }
    return nullptr;
}

ModulationModel::View ModulationModel::view() const
{
    View view;
    const GridModel::Selection selection = session_.grid().selection();
    using Kind = GridModel::Selection::Kind;
    if (selection.kind != Kind::track && selection.kind != Kind::clip
        && selection.kind != Kind::empty_slot) {
        return view;
    }
    const engine::Project& project = session_.project();
    if (selection.track >= project.tracks().size()) {
        return view;
    }
    const engine::Track& track = project.tracks()[selection.track];
    view.shown = true;
    view.target = {session_.generation(), track.id};
    view.track_name = track.name;
    view.mapping = mapping();
    for (std::size_t n = 0; n < track.modulators.size(); ++n) {
        const engine::Lfo& lfo = track.modulators[n];
        view.lfos.push_back({.id = lfo.id,
                             .name = "LFO " + std::to_string(n + 1),
                             .waveform = "Sine",
                             .rate_hz = lfo.rate_hz});
        if (selected_ && selected_->project == session_.generation() && selected_->lfo == lfo.id) {
            view.selected = lfo.id;
        }
    }
    if (!view.selected) {
        return view;
    }
    for (const engine::ModulationAmount& amount : project.amounts()) {
        if (amount.source != *view.selected) {
            continue;
        }
        view.amounts.push_back({.id = amount.id,
                                .destination = destination_name(project, amount.destination),
                                .strength = amount.strength,
                                // Curves come with MOD-4; until then, each is straight.
                                .curve = "Straight",
                                .mode = "Offset"});
    }
    return view;
}

template <class Make>
std::string ModulationModel::edit(std::string name, Make&& make, Gesture gesture, Delivery delivery)
{
    try {
        return session_.editor().edit(std::move(name), std::forward<Make>(make), gesture, delivery);
    } catch (const std::exception&) {
        // What the Project refuses is refused here first; this is for what was
        // missed, so that it is a message and not the end of the app.
        return could_not;
    }
}

// ---- LFOs ---------------------------------------------------------------------

std::string ModulationModel::add_lfo(const Target& target)
{
    if (find(target) == nullptr) {
        return track_gone;
    }
    return edit("Add LFO", [&]() -> std::string {
        select(session_.project().add_lfo(target.track));
        return {};
    });
}

std::string ModulationModel::remove_lfo(const Target& target, engine::ModulatorId id)
{
    const engine::Track* track = find(target);
    if (track == nullptr) {
        return track_gone;
    }
    if (std::ranges::find(track->modulators, id, &engine::Lfo::id) == track->modulators.end()) {
        return lfo_gone;
    }
    return edit("Remove LFO", [&]() -> std::string {
        session_.project().remove_lfo(id);
        if (mapping_ && mapping_->lfo == id) {
            mapping_.reset();
        }
        return {};
    });
}

std::string ModulationModel::set_lfo_rate(const Target& target, engine::ModulatorId id,
                                          double rate_hz, Gesture gesture)
{
    const engine::Track* track = find(target);
    if (track == nullptr) {
        return track_gone;
    }
    if (std::ranges::find(track->modulators, id, &engine::Lfo::id) == track->modulators.end()) {
        return lfo_gone;
    }
    if (std::isnan(rate_hz)) {
        return "That is not a rate.";
    }
    const double rate = std::clamp(rate_hz, engine::Lfo::min_rate_hz, engine::Lfo::max_rate_hz);
    return edit(
        "Change LFO Rate",
        [&]() -> std::string {
            session_.project().set_lfo_rate(id, rate);
            return {};
        },
        gesture, Delivery::every(drag_interval));
}

// ---- Mapping ------------------------------------------------------------------

void ModulationModel::start_mapping(engine::ModulatorId id)
{
    select(id);
    mapping_ = Picked{session_.generation(), id};
}

bool ModulationModel::mapping() const
{
    return mapping_ && lfo(*mapping_) != nullptr;
}

std::string ModulationModel::click_track_volume(engine::TrackId track)
{
    return map_to(engine::TrackVolumeDestination{track}, track_gone);
}

std::string ModulationModel::click_cv_level(engine::DeviceId device)
{
    return map_to(engine::CvLevelDestination{device}, device_gone);
}

std::string ModulationModel::map_to(const engine::ModulationDestination& destination,
                                    const char* gone)
{
    if (!mapping_) {
        return "Pick a modulator to map first.";
    }
    const Picked source = *mapping_;
    mapping_.reset();
    if (lfo(source) == nullptr) {
        return lfo_gone;
    }
    engine::TrackId track{};
    try {
        track = session_.project().destination_track(destination);
    } catch (const std::out_of_range&) {
        return gone;
    }
    if (session_.project().lfo_track(source.lfo) != track) {
        return "A track's LFO can modulate only that track for now.";
    }
    return edit("Map Modulation", [&]() -> std::string {
        (void)session_.project().add_offset(source.lfo, destination,
                                            engine::ModulationAmount::default_strength);
        return {};
    });
}

// ---- The panel ----------------------------------------------------------------

std::string ModulationModel::set_strength(engine::AmountId amount, double strength, Gesture gesture)
{
    const auto& amounts = session_.project().amounts();
    if (std::ranges::find(amounts, amount, &engine::ModulationAmount::id) == amounts.end()) {
        return amount_gone;
    }
    if (std::isnan(strength)) {
        return "That is not a strength.";
    }
    const double clamped = std::clamp(strength, engine::ModulationAmount::min_strength,
                                      engine::ModulationAmount::max_strength);
    return edit(
        "Change Modulation Strength",
        [&]() -> std::string {
            session_.project().set_amount_strength(amount, clamped);
            return {};
        },
        gesture, Delivery::every(drag_interval));
}

std::string ModulationModel::remove_amount(engine::AmountId amount)
{
    const auto& amounts = session_.project().amounts();
    if (std::ranges::find(amounts, amount, &engine::ModulationAmount::id) == amounts.end()) {
        return amount_gone;
    }
    return edit("Remove Modulation", [&]() -> std::string {
        session_.project().remove_amount(amount);
        return {};
    });
}

ControlSpec ModulationModel::strength_control()
{
    return {.min = control_from_strength(engine::ModulationAmount::min_strength),
            .max = control_from_strength(engine::ModulationAmount::max_strength),
            .default_value = control_from_strength(engine::ModulationAmount::default_strength),
            .unit = "%",
            .decimals = 1};
}

ControlSpec ModulationModel::rate_control()
{
    return {.min = engine::Lfo::min_rate_hz,
            .max = engine::Lfo::max_rate_hz,
            .default_value = engine::Lfo::default_rate_hz,
            .unit = "Hz",
            .decimals = 2};
}

} // namespace evenflow::app
