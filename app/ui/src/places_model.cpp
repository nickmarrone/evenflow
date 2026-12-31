// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/places_model.hpp>

#include <algorithm>

namespace evenflow::app {

using engine::Place;
using engine::PlaceId;
using engine::Tick;

namespace {

constexpr const char* taken = "There is a place already.";

} // namespace

PlacesModel::PlacesModel(ProjectEditor& editor, engine::Engine& engine) noexcept
    : editor_(editor), project_(editor.project()), engine_(engine)
{
}

const Place* PlacesModel::find(PlaceId place) const { return project_.place(place); }

std::vector<PlacesModel::View> PlacesModel::places() const
{
    const auto goes_to = engine_.transport().state().goes_to;
    std::vector<View> views;
    for (const Place& place : project_.places()) {
        views.push_back({.id = place.id,
                         .at = place.at,
                         .name = place.name.empty()
                                     ? "Place " + std::to_string(views.size() + 1)
                                     : place.name,
                         .colour = place.colour,
                         .stops = place.stops,
                         .waits = goes_to == place.at});
    }
    return views;
}

Tick PlacesModel::position() const { return engine_.transport().state().tick; }

std::optional<PlacesModel::Waiting> PlacesModel::waiting() const
{
    const engine::TransportState state = engine_.transport().state();
    if (!state.goes_to) {
        return std::nullopt;
    }
    for (const View& place : places()) {
        if (place.at == *state.goes_to) {
            return Waiting{.place = place, .left = std::max<Tick>(state.leaves_at - state.tick, 0)};
        }
    }
    return std::nullopt;
}

std::string PlacesModel::add(Tick at)
{
    at = std::max<Tick>(at, 0);
    if (project_.place_at(at) != nullptr) {
        return taken;
    }
    return editor_.edit("Add Place", [&] { (void)project_.add_place(at, {}); });
}

Tick PlacesModel::move(PlaceId place, Tick to, Gesture gesture)
{
    const Place* const moved = find(place);
    if (moved == nullptr) {
        return to;
    }
    to = std::max<Tick>(to, 0);
    if (to != moved->at && project_.place_at(to) == nullptr) {
        (void)editor_.edit("Move Place", [&] { project_.move_place(place, to); }, gesture);
    }
    const Place* const now = find(place);
    return now != nullptr ? now->at : to;
}

std::string PlacesModel::rename(PlaceId place, const std::string& name)
{
    const Place* const named = find(place);
    if (named == nullptr || named->name == name) {
        return {};
    }
    return editor_.edit("Rename Place", [&] { project_.rename_place(place, name); });
}

std::string PlacesModel::set_colour(PlaceId place, std::optional<engine::Colour> colour)
{
    if (find(place) == nullptr) {
        return {};
    }
    return editor_.edit("Change Place Colour", [&] { project_.set_place_colour(place, colour); });
}

std::string PlacesModel::set_stops(PlaceId place, bool stops)
{
    if (find(place) == nullptr) {
        return {};
    }
    return editor_.edit("Change Stop Here", [&] { project_.set_place_stops(place, stops); });
}

std::string PlacesModel::remove(PlaceId place)
{
    if (find(place) == nullptr) {
        return {};
    }
    return editor_.edit("Delete Place", [&] { project_.remove_place(place); });
}

void PlacesModel::go(PlaceId place)
{
    const Place* const to = find(place);
    if (to == nullptr) {
        return;
    }
    if (engine_.transport().state().goes_to == to->at) {
        stay();
        return;
    }
    (void)engine_.transport().go(to->at, project_.launch_quantization());
}

void PlacesModel::stay() { (void)engine_.transport().stay(); }

bool PlacesModel::go_to_number(std::size_t number)
{
    if (number >= project_.places().size()) {
        return false;
    }
    go(project_.places()[number].id);
    return true;
}

bool PlacesModel::go_to_next()
{
    const engine::TransportState state = engine_.transport().state();
    const auto& places = project_.places();
    const auto next =
        std::ranges::upper_bound(places, state.goes_to.value_or(state.tick), {}, &Place::at);
    if (next == places.end()) {
        return false;
    }
    go(next->id);
    return true;
}

bool PlacesModel::go_to_previous()
{
    const engine::TransportState state = engine_.transport().state();
    Tick from = state.goes_to.value_or(state.tick);
    if (state.playing && !state.goes_to) {
        // Else a place could not be left behind: the one just passed would be gone to again.
        from = std::max<Tick>(from - state.meter.signature.ticks_per_beat(), 0);
    }
    const auto& places = project_.places();
    const auto here = std::ranges::lower_bound(places, from, {}, &Place::at);
    if (here == places.begin()) {
        return false;
    }
    go(std::prev(here)->id);
    return true;
}

std::string PlacesModel::loop_from(PlaceId place)
{
    const Place* const from = find(place);
    if (from == nullptr) {
        return {};
    }
    const Tick start = from->at;
    const auto& places = project_.places();
    const auto next = std::ranges::upper_bound(places, start, {}, &Place::at);
    Tick end = 0;
    if (next != places.end()) {
        end = next->at;
    } else {
        for (const engine::Track& track : project_.tracks()) {
            if (!track.timeline.empty()) {
                end = std::max(end, track.timeline.back().end(project_.tempo_map()));
            }
        }
    }
    const engine::LoopRange range{.start = start, .end = end};
    if (!range.valid()) {
        return next == places.end() ? "Nothing comes after this place."
                                    : "The next place is too near to loop up to it.";
    }
    return editor_.edit("Set Loop Range", [&] { project_.set_loop_range(range); });
}

} // namespace evenflow::app
