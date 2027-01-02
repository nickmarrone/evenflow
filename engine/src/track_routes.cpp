// SPDX-License-Identifier: AGPL-3.0-or-later

#include "track_routes.hpp"

#include <algorithm>
#include <variant>

namespace evenflow::engine {
namespace {

std::optional<TrackId> id_of_track(const Track* track)
{
    return track != nullptr ? std::optional(track->id) : std::nullopt;
}

std::optional<TrackId> track_of_notes(const Project& project, const NotesSource& from)
{
    const auto* const module = std::get_if<ModulatorId>(&from);
    return module != nullptr ? project.modulator_owner(*module).track
                             : std::optional(std::get<TrackId>(from));
}

std::optional<TrackId> track_of_notes(const Project& project, const NotesInput& to)
{
    if (const auto* const layer = std::get_if<LayerId>(&to)) {
        return id_of_track(project.track_with(*layer));
    }
    const auto* const module = std::get_if<ModulatorId>(&to);
    return module != nullptr ? project.modulator_owner(*module).track
                             : std::optional(std::get<TrackId>(to));
}

} // namespace

std::vector<TrackId> sound_goes_to(std::span<const Track> tracks, const Track& track,
                                   std::optional<TrackId> group)
{
    std::vector<TrackId> next;
    if (track.audio_output.kind == AudioOutput::Kind::main_or_group && group) {
        next.push_back(*group);
    } else if (track.audio_output.kind == AudioOutput::Kind::track) {
        next.push_back(track.audio_output.track);
    }
    for (const Track& other : tracks) {
        if (other.audio_input.track == track.id) {
            next.push_back(other.id);
        }
    }
    return next;
}

std::optional<TrackId> track_of_source(const Project& project, const ModulationSource& source)
{
    return std::visit(
        [&project]<class From>(const From& from) -> std::optional<TrackId> {
            if constexpr (std::is_same_v<From, ModuleOutput>) {
                return project.modulator_owner(from.module).track;
            } else if constexpr (std::is_same_v<From, MacroId>) {
                return id_of_track(project.track_with(from));
            } else if constexpr (std::is_same_v<From, TransportSource>) {
                return std::nullopt;
            } else if constexpr (requires { from.device; }) {
                return id_of_track(project.track_with(from.device));
            } else {
                return from.track;
            }
        },
        source);
}

std::vector<Route> routes(const Project& project)
{
    std::vector<Route> all;
    const auto add = [&all](const Route& route) {
        if (route.from != route.to) {
            all.push_back(route);
        }
    };
    const auto add_chosen = [&add](const Track& track) {
        for_each_route(track, [&](RouteKind kind, const std::optional<TrackId>& chosen) {
            if (!chosen) {
                return;
            }
            if (kind == RouteKind::midi_output) {
                add({.kind = kind, .from = track.id, .to = chosen});
            } else {
                add({.kind = kind, .from = chosen, .to = track.id});
            }
        });
    };
    for (const Track& track : project.tracks()) {
        if (track.audio_output.kind == AudioOutput::Kind::main_or_group && track.group) {
            add({.kind = RouteKind::group, .from = track.id, .to = track.group});
        } else if (track.audio_output.kind == AudioOutput::Kind::track) {
            add({.kind = RouteKind::output, .from = track.id, .to = track.audio_output.track});
        }
        if (track.audio_input.main) {
            add({.kind = RouteKind::audio_input, .from = main_track, .to = track.id});
        }
        for (const Send& send : track.sends) {
            add({.kind = RouteKind::send, .from = track.id, .to = send.to});
        }
        add_chosen(track);
    }
    add_chosen(project.main());
    for (const Modulator& modulator : project.modulators()) {
        if (const Follower* const follower = modulator.follower()) {
            // Without a track of its own it listens to Main.
            add({.kind = RouteKind::follower, .from = follower->source.value_or(main_track)});
        }
    }
    for (const ModulationAmount& amount : project.amounts()) {
        add({.kind = RouteKind::mapping,
             .from = track_of_source(project, amount.source),
             .to = project.track_of(amount.destination),
             .mapping = &amount});
    }
    for (const NotesCable& cable : project.notes_cables()) {
        add({.kind = RouteKind::notes_cable,
             .from = track_of_notes(project, cable.from),
             .to = track_of_notes(project, cable.to)});
    }
    return all;
}

std::optional<std::vector<TrackId>> heard_by(std::span<const Route> ways, TrackId id)
{
    for (const Route& way : ways) {
        // What reaches the Project, or a control of Main such as the Crossfader, may reach any
        // track from there, and so may Main's sound.
        if (way.from
            && (!way.to || way.from == main_track
                || (way.to == main_track && way.kind == RouteKind::mapping))) {
            return std::nullopt;
        }
    }
    std::vector<TrackId> heard{id};
    for (std::size_t n = 0; n < heard.size(); ++n) {
        for (const Route& way : ways) {
            if (way.from && way.to == heard[n] && std::ranges::count(heard, *way.from) == 0) {
                heard.push_back(*way.from);
            }
        }
    }
    return heard;
}

bool is_of_strip(const ModulationDestination& destination)
{
    return std::holds_alternative<TrackVolumeDestination>(destination)
           || std::holds_alternative<TrackPanDestination>(destination)
           || std::holds_alternative<TrackMuteDestination>(destination)
           || std::holds_alternative<SendLevelDestination>(destination);
}

Project with_what_it_hears(const Project& project, TrackId id)
{
    Project alone = project;
    const auto heard = heard_by(routes(project), id);
    if (!heard) {
        return alone;
    }
    std::vector<TrackId> others;
    for (const Track& track : project.tracks()) {
        if (std::ranges::count(*heard, track.id) != 0) {
            continue;
        }
        if (track.kind == TrackKind::group) {
            alone.ungroup(track.id); // and what it holds may be heard
        } else {
            others.push_back(track.id);
        }
    }
    for (const TrackId other : others) {
        alone.remove_track(other);
    }
    while (!alone.main().devices.empty()) {
        alone.remove_device(main_track, id_of(alone.main().devices.back()));
    }
    return alone;
}

} // namespace evenflow::engine
