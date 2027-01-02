// SPDX-License-Identifier: AGPL-3.0-or-later

// Every way from one track to another is known in one place, whatever has a rule about it: one of
// each kind, taken from a table that has to name them all.

#include "../../engine/src/track_routes.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::engine;

namespace {

struct Song {
    evenflow::test::TempFolder folder;
    Project project{folder.path(), 2};
    TrackId from = project.add_audio_track("From");
    TrackId to = project.add_audio_track("To");
    TrackId keys = project.add_midi_track("Keys");
    TrackId more_keys = project.add_midi_track("More keys");

    [[nodiscard]] std::vector<Route> of(RouteKind kind) const
    {
        std::vector<Route> all = routes(project);
        std::erase_if(all, [kind](const Route& route) { return route.kind != kind; });
        return all;
    }
};

struct Way {
    std::string name;
    RouteKind kind{};
    // Makes one, and says from which track to which; none is the Project.
    std::function<Route(Song&)> make;
};

void listen(Project& project, ModulatorId follower, TrackId to)
{
    Modulator changed = project.modulator(follower);
    changed.follower()->source = to;
    project.set_modulator(changed);
}

DeviceId compressor_hearing(Project& project, TrackId on, TrackId source)
{
    const DeviceId made = project.add_device(on, EffectDevice::of(EffectKind::compressor));
    project.set_device(on, made, &EffectDevice::sidechain, Sidechain{.source = source});
    return made;
}

const std::vector<Way>& every_way()
{
    using Kind = RouteKind;
    static const std::vector<Way> all{
        {"into its Group", Kind::group,
         [](Song& song) {
             const TrackId group = song.project.group_tracks({song.from}, "Group");
             return Route{.from = song.from, .to = group};
         }},
        {"to an Audio Track", Kind::output,
         [](Song& song) {
             song.project.set_track_output(song.from, AudioOutput::to_track(song.to));
             return Route{.from = song.from, .to = song.to};
         }},
        {"as an input", Kind::audio_input,
         [](Song& song) {
             song.project.set_track_input(song.to, song.from);
             return Route{.from = song.from, .to = song.to};
         }},
        {"from Main as an input", Kind::audio_input,
         [](Song& song) {
             song.project.set_main_input(song.to);
             return Route{.from = main_track, .to = song.to};
         }},
        {"by notes sent", Kind::midi_output,
         [](Song& song) {
             song.project.set_track_midi_output(song.keys,
                                                MidiOutputTarget::to_track(song.more_keys, 1));
             return Route{.from = song.keys, .to = song.more_keys};
         }},
        {"by notes taken", Kind::midi_input,
         [](Song& song) {
             song.project.set_track_midi_input(song.more_keys, {.track = song.keys});
             return Route{.from = song.keys, .to = song.more_keys};
         }},
        {"by a sidechain", Kind::sidechain,
         [](Song& song) {
             (void)compressor_hearing(song.project, song.to, song.from);
             return Route{.from = song.from, .to = song.to};
         }},
        {"by a sidechain in a Layer", Kind::sidechain,
         [](Song& song) {
             const DeviceId heard = compressor_hearing(song.project, song.to, song.from);
             (void)song.project.stack_devices(song.to, heard, heard);
             return Route{.from = song.from, .to = song.to};
         }},
        {"by a sidechain on Main", Kind::sidechain,
         [](Song& song) {
             (void)compressor_hearing(song.project, main_track, song.from);
             return Route{.from = song.from, .to = main_track};
         }},
        {"by a follower", Kind::follower,
         [](Song& song) {
             listen(song.project, song.project.add_follower(song.to), song.from);
             return Route{.from = song.from, .to = song.to};
         }},
        {"by a follower of the Project", Kind::follower,
         [](Song& song) {
             listen(song.project, song.project.add_follower(std::nullopt), song.from);
             return Route{.from = song.from};
         }},
        {"by a mapping", Kind::mapping,
         [](Song& song) {
             (void)song.project.add_offset(LaunchSource{song.from}, TrackPanDestination{song.to},
                                           0.5);
             return Route{.from = song.from, .to = song.to};
         }},
        {"by a mapping to a control of Main", Kind::mapping,
         [](Song& song) {
             (void)song.project.add_offset(LaunchSource{song.from}, CrossfaderDestination{}, 0.5);
             return Route{.from = song.from, .to = main_track};
         }},
        {"by a cable of notes", Kind::notes_cable,
         [](Song& song) {
             (void)song.project.add_notes_cable(song.keys, song.project.add_notes_to_cv(song.to));
             return Route{.from = song.keys, .to = song.to};
         }},
    };
    return all;
}

} // namespace

TEST_CASE("Each way from a track to another is found", "[engine][track_routes][FRZ-6][TRK-20]")
{
    const Way& way = every_way()[GENERATE(range(std::size_t{0}, every_way().size()))];
    INFO(way.name);
    Song song;
    CHECK(routes(song.project).empty());
    const Route made = way.make(song);
    const std::vector<Route> found = song.of(way.kind);
    REQUIRE(found.size() == 1);
    CHECK(found.front().from == made.from);
    CHECK(found.front().to == made.to);
    CHECK((found.front().mapping != nullptr) == (way.kind == RouteKind::mapping));
    CHECK(routes(song.project).size() == 1);
}

TEST_CASE("A way goes with either of its tracks", "[engine][track_routes][TRK-20][SIDE-2][FOL-1]")
{
    const Way& way = every_way()[GENERATE(range(std::size_t{0}, every_way().size()))];
    INFO(way.name);
    for (const bool first : {true, false}) {
        Song song;
        const Route made = way.make(song);
        const std::optional<TrackId> gone = first ? made.from : made.to;
        if (!gone || *gone == main_track) {
            continue;
        }
        song.project.remove_track(*gone);
        for (const Route& left : routes(song.project)) {
            CHECK(left.from != gone);
            CHECK(left.to != gone);
        }
        // Nor is it in the file, which would not open again.
        CHECK_NOTHROW(read_project_document(project_document(song.project), song.folder.path()));
    }
}

TEST_CASE("A Send is a way to each Return", "[engine][track_routes][SEND-2]")
{
    Song song;
    const TrackId back = song.project.add_return("Return");
    const std::vector<Route> sends = song.of(RouteKind::send);
    CHECK(std::ranges::all_of(sends, [back](const Route& send) { return send.to == back; }));
    CHECK(std::ranges::count(sends, song.from, &Route::from) == 1);
    CHECK(std::ranges::count(sends, song.keys, &Route::from) == 1);
}

TEST_CASE("The table of ways has every kind", "[engine][track_routes]")
{
    for (auto kind = RouteKind{}; kind <= RouteKind::notes_cable;
         kind = static_cast<RouteKind>(static_cast<int>(kind) + 1)) {
        INFO(static_cast<int>(kind));
        CHECK((kind == RouteKind::send
               || std::ranges::count(every_way(), kind, &Way::kind) > 0));
    }
}
