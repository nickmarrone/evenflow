// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Which track reaches which, and how: the one list of every way there is. Whoever has a rule about
// it, such as what a freeze renders or which outputs would close a loop, takes the kinds from here
// that the rule is about. A new kind of way is a line in for_each_route() or in routes().

#include <evenflow/engine/project.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace evenflow::engine {

enum class RouteKind : std::uint8_t {
    group,       // the sound of a track in a Group that goes there
    output,      // the sound of a track that goes to an Audio Track (TRK-20)
    audio_input, // the sound that an Audio Track takes from another (TRK-23), or from Main
    send,        // a Send to a Return
    midi_output, // the notes of a MIDI Track that go to another (TRK-26)
    midi_input,  // those that a MIDI Track takes from another
    sidechain,   // what a Device listens to (SIDE-1)
    follower,    // what a follower listens to (FOL-1)
    mapping,     // what a Modulation Source moves
    notes_cable, // notes that a cable brings (TOOL-49)
};

// From what plays to what hears it. None stands for what is the Project's: that can reach any
// track, and be reached by any.
struct Route {
    RouteKind kind{};
    std::optional<TrackId> from{};
    std::optional<TrackId> to{};
    const ModulationAmount* mapping = nullptr; // of that kind, in the Project asked
};

// Calls `visit` with the kind of each way into this track, or out of it, that the track itself
// says, and with the std::optional<TrackId> that says it: none where nothing is chosen, or for a
// follower its own track. Group, output and Sends are not among them, as they are not chosen
// like that.
template <typename SomeTrack, typename Visit>
void for_each_route(SomeTrack& track, Visit&& visit)
{
    visit(RouteKind::audio_input, track.audio_input.track);
    visit(RouteKind::midi_input, track.midi_input.track);
    if (track.midi_output) {
        visit(RouteKind::midi_output, track.midi_output->track);
    }
    for_each_device(track.devices, [&visit](auto& device) {
        if (auto* const sidechain = sidechain_of(device)) {
            visit(RouteKind::sidechain, sidechain->source);
        }
    });
    for_each_modulators(track, [&visit](auto& modulators, const auto&) {
        for (auto& modulator : modulators) {
            if (auto* const follower = modulator.follower()) {
                visit(RouteKind::follower, follower->source);
            }
        }
    });
}

// Where the sound of `track` goes on to if it is in `group`: the routes of the kinds group,
// output and audio_input. Not by its Sends, which may close loops (SEND-6).
[[nodiscard]] std::vector<TrackId> sound_goes_to(std::span<const Track> tracks, const Track& track,
                                                 std::optional<TrackId> group);

// The track that a Source is on, perhaps Main; none for what is the Project's.
[[nodiscard]] std::optional<TrackId> track_of_source(const Project& project,
                                                     const ModulationSource& source);

// Every one, those of Main and of the Project too, but for what stays on its track. A Send is one
// whatever its level, as that can be moved.
[[nodiscard]] std::vector<Route> routes(const Project& project);

// This track, first, and those that it can hear or is moved by, whose sound is rendered with its
// own. None where that is not certain: then it may be all of them, and Main.
[[nodiscard]] std::optional<std::vector<TrackId>> heard_by(std::span<const Route> ways,
                                                           TrackId track);

// Whether a Destination is one of a track's strip, which goes on working when it is frozen.
[[nodiscard]] bool is_of_strip(const ModulationDestination& destination);

// The Project with nothing but this track and those that it can hear, or are moved by, to render
// its sound: 64 tracks would otherwise each play the Devices of all 64, with the Groups and
// Returns they go to. Where what it hears is not certain all of them stay.
[[nodiscard]] Project with_what_it_hears(const Project& project, TrackId track);

} // namespace evenflow::engine
