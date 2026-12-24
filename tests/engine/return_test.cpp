// SPDX-License-Identifier: AGPL-3.0-or-later

// Returns and Sends as the Project holds them, saves them and takes them back
// (SEND-1..4). How they play is in tests/engine/return_playback_test.cpp.

#include "../support/arrange.hpp"
#include "reopened.hpp"
#include "wav_writer.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using evenflow::test::mappings_of;

namespace {

constexpr double silent = -std::numeric_limits<double>::infinity();

PluginInfo plugin(std::string id, std::string feature = "audio-effect")
{
    PluginInfo info;
    info.format = PluginFormat::clap;
    info.file = "/plugins/" + id + ".clap";
    info.name = id;
    info.id = std::move(id);
    info.features = {std::move(feature)};
    return info;
}

using Names = std::vector<std::string>;
using evenflow::test::set_track_group;
using evenflow::test::reopened;

Names names(const Project& project)
{
    Names found;
    for (const Track& track : project.tracks()) {
        found.push_back(track.name);
    }
    return found;
}

// What the track sends to, in order, by name.
Names sends_of(const Project& project, TrackId track)
{
    Names found;
    for (const Send& send : project.track(track).sends) {
        found.push_back(project.track(send.to).name);
    }
    return found;
}

// kick, Drums {snare}, bass | Echo, Room
struct Sending {
    Project project{std::filesystem::temp_directory_path(), 2};
    TrackId kick = project.add_audio_track("kick");
    TrackId echo = project.add_return("Echo");
    TrackId drums = project.add_group("Drums");
    TrackId snare = project.add_audio_track("snare");
    TrackId room = project.add_return("Room");
    TrackId bass = project.add_midi_track("bass");

    Sending() { set_track_group(project, snare, drums); }
};

} // namespace

TEST_CASE("Returns stand after the tracks, in an order of their own", "[engine][SEND-1]")
{
    Sending sending;
    Project& project = sending.project;
    const Names all{"kick", "Drums", "snare", "bass", "Echo", "Room"};
    CHECK(names(project) == all);
    CHECK(project.track(sending.echo).kind == TrackKind::return_track);
    CHECK(project.first_return() == 4);

    SECTION("they move among themselves")
    {
        project.move_track(sending.room, 0);
        CHECK(names(project) == Names{"kick", "Drums", "snare", "bass", "Room", "Echo"});
        project.move_track(sending.room, 99);
        CHECK(names(project) == all);
        project.place_tracks({sending.room}, std::nullopt, sending.echo);
        CHECK(names(project) == Names{"kick", "Drums", "snare", "bass", "Room", "Echo"});
    }
    SECTION("the tracks stay before them")
    {
        project.move_track(sending.kick, 99);
        CHECK(names(project) == Names{"Drums", "snare", "bass", "kick", "Echo", "Room"});
        project.place_tracks({sending.drums}, std::nullopt, std::nullopt);
        CHECK(names(project) == Names{"bass", "kick", "Drums", "snare", "Echo", "Room"});
        project.place_tracks({sending.bass}, std::nullopt, sending.room);
        CHECK(names(project) == Names{"kick", "Drums", "snare", "bass", "Echo", "Room"});
        set_track_group(project, sending.snare, std::nullopt);
        set_track_group(project, sending.bass, sending.drums);
        set_track_group(project, sending.bass, std::nullopt);
        CHECK(names(project) == Names{"kick", "Drums", "bass", "snare", "Echo", "Room"});
        (void)project.duplicate_track(sending.snare);
        CHECK(names(project)
              == Names{"kick", "Drums", "bass", "snare", "snare copy", "Echo", "Room"});
    }
    SECTION("a track never goes among them, nor one of them among the tracks or in a Group")
    {
        const std::string before = project_document(project);
        CHECK_THROWS_AS(set_track_group(project, sending.echo, sending.drums),
                        std::invalid_argument);
        CHECK_THROWS_AS(set_track_group(project, sending.kick, sending.echo),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.place_tracks({sending.echo}, std::nullopt, sending.kick),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.group_tracks({sending.bass, sending.echo}, "Both"),
                        std::invalid_argument);
        CHECK(project_document(project) == before);
    }
    CHECK(project_document(reopened(project)) == project_document(project));
}

TEST_CASE("Every track has one Send to each Return", "[engine][SEND-2]")
{
    Sending sending;
    Project& project = sending.project;
    for (const Track& track : project.tracks()) {
        CAPTURE(track.name);
        CHECK(sends_of(project, track.id) == Names{"Echo", "Room"});
        for (const Send& send : track.sends) {
            CHECK(send.level_db == silent);
            CHECK_FALSE(send.pre_fader);
        }
    }
    project.set_send_level(sending.kick, sending.room, -12.0);

    SECTION("in the order of the Returns")
    {
        project.move_track(sending.room, 0);
        CHECK(sends_of(project, sending.kick) == Names{"Room", "Echo"});
        CHECK(project.send(sending.kick, sending.room).level_db == -12.0);
    }
    SECTION("a new Return adds one, and deleting it takes it away, as one step to undo")
    {
        const std::string before = project_document(project);
        const ProjectSnapshot without = project.snapshot();
        const TrackId plate = project.add_return("Plate");
        CHECK(sends_of(project, sending.snare) == Names{"Echo", "Room", "Plate"});
        CHECK(sends_of(project, plate) == Names{"Echo", "Room", "Plate"});
        project.set_send_level(sending.snare, plate, -3.0);
        const ProjectSnapshot with = project.snapshot(&without);
        CHECK_FALSE(with == without);

        project.remove_track(plate);
        CHECK(sends_of(project, sending.snare) == Names{"Echo", "Room"});
        project.restore(with);
        CHECK(sends_of(project, sending.snare) == Names{"Echo", "Room", "Plate"});
        CHECK(project.send(sending.snare, plate).level_db == -3.0);
        project.restore(without);
        CHECK(project_document(project) == before);
    }
    SECTION("a copy sends what its original does")
    {
        project.set_send_pre_fader(sending.kick, sending.room, true);
        const TrackId copy = project.duplicate_track(sending.kick);
        CHECK(project.track(copy).sends == project.track(sending.kick).sends);
    }
    SECTION("nothing sends to a Return's copy yet")
    {
        project.set_send_level(sending.room, sending.echo, -6.0);
        const TrackId copy = project.duplicate_track(sending.room);
        CHECK(names(project)
              == Names{"kick", "Drums", "snare", "bass", "Echo", "Room", "Room copy"});
        CHECK(sends_of(project, sending.kick) == Names{"Echo", "Room", "Room copy"});
        CHECK(project.send(sending.kick, copy).level_db == silent);
        CHECK(project.send(copy, sending.echo).level_db == -6.0);
        CHECK(project.send(copy, copy).level_db == silent);
    }
}

TEST_CASE("A Send has a level up to 0 dB, and is post-fader or pre-fader",
          "[engine][SEND-3][SEND-4]")
{
    Sending sending;
    Project& project = sending.project;
    project.set_send_level(sending.kick, sending.echo, -6.5);
    CHECK(project.send(sending.kick, sending.echo).level_db == -6.5);
    project.set_send_level(sending.kick, sending.echo, 3.0);
    CHECK(project.send(sending.kick, sending.echo).level_db == 0.0);
    project.set_send_pre_fader(sending.kick, sending.echo, true);
    CHECK(project.send(sending.kick, sending.echo).pre_fader);
    CHECK_FALSE(project.send(sending.kick, sending.room).pre_fader);

    // The engine's copy takes them with the other mixer settings.
    Project copy = reopened(project);
    project.set_send_level(sending.kick, sending.echo, -1.0);
    project.set_send_pre_fader(sending.kick, sending.echo, false);
    copy.take_mixer_from(project);
    CHECK(project_document(copy) == project_document(project));

    CHECK_THROWS_AS(project.set_send_level(sending.kick, sending.echo,
                                           std::numeric_limits<double>::quiet_NaN()),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_send_level(sending.kick, sending.bass, 0.0), std::out_of_range);
    CHECK_THROWS_AS(project.set_send_level(main_track, sending.echo, 0.0), std::out_of_range);
    CHECK_THROWS_AS(project.set_send_pre_fader(sending.kick, sending.kick, true),
                    std::out_of_range);
    CHECK(project_document(copy) == project_document(project));
}

TEST_CASE("A Send's level is a Destination", "[engine][SEND-3][MOD-12]")
{
    Sending sending;
    Project& project = sending.project;
    const ModulatorId lfo = project.add_lfo(sending.kick);
    const SendLevelDestination level{.track = sending.kick, .to = sending.room};
    const AmountId amount = project.add_offset(lfo, level, 0.5);
    CHECK_THROWS_AS(project.add_offset(lfo, SendLevelDestination{sending.kick, sending.bass}, 0.5),
                    std::out_of_range);
    CHECK_THROWS_AS(project.add_offset(lfo, SendLevelDestination{main_track, sending.room}, 0.5),
                    std::out_of_range);

    SECTION("a Range mapping goes up to 0 dB")
    {
        project.set_amount_range(amount, silent, 6.0);
        CHECK(mappings_of(project)[0].minimum == silent);
        CHECK(mappings_of(project)[0].maximum == 0.0);
    }
    SECTION("a copy is modulated like its original")
    {
        const TrackId copy = project.duplicate_track(sending.kick);
        REQUIRE(mappings_of(project).size() == 2);
        CHECK(mappings_of(project)[1].destination
              == ModulationDestination{SendLevelDestination{copy, sending.room}});
    }
    SECTION("it goes with its Return")
    {
        const std::string before = project_document(project);
        const ProjectSnapshot snapshot = project.snapshot();
        project.remove_track(sending.echo);
        CHECK(mappings_of(project).size() == 1);
        project.remove_track(sending.room);
        CHECK(mappings_of(project).empty());
        project.restore(snapshot);
        CHECK(project_document(project) == before);
    }
    CHECK(project_document(reopened(project)) == project_document(project));
}

TEST_CASE("A Return has a strip, audio effects and Modulators, and no Instrument, input or clips",
          "[engine][SEND-1]")
{
    const evenflow::test::TempFolder sources;
    Sending sending;
    Project& project = sending.project;
    const TrackId echo = sending.echo;
    project.set_track_volume(echo, -6.0);
    project.set_track_pan(echo, 0.5);
    const DeviceId effect = project.add_plugin_effect(echo, plugin("delay"));
    const ModulatorId lfo = project.add_lfo(echo);
    (void)project.add_offset(lfo, TrackVolumeDestination{echo}, 0.5);
    (void)project.add_offset(lfo, PluginParameterDestination{effect, 3}, 0.5);

    const std::string before = project_document(project);
    CHECK_THROWS_AS(project.set_instrument(echo, plugin("synth", "instrument")),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(echo, PitchGateDevice{}), std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(echo, CvLevelDevice{}), std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(echo, ClockDevice{}), std::invalid_argument);
    const auto file =
        sources.write("a.wav", evenflow::test::float_wav_file(48000, {{0.5f, 0.25f}}));
    CHECK_THROWS_AS(project.import_audio_clip(echo, 0, file), IncompatibleSlot);
    CHECK_THROWS_AS(project.create_midi_clip(echo, 0), IncompatibleSlot);
    CHECK_THROWS_AS(project.set_track_midi_output(echo, MidiOutputTarget{.port = "synth"}),
                    IncompatibleSlot);
    CHECK_THROWS_AS(project.set_track_midi_input(echo, MidiInputSource{}), IncompatibleSlot);
    CHECK_THROWS_AS(project.set_folded(echo, true), std::invalid_argument);
    CHECK(project_document(project) == before);
    CHECK(project_document(reopened(project)) == before);
}

TEST_CASE("Only a Return is solo safe, and the Project remembers it", "[engine][MIX-13][PRJ-2]")
{
    Sending sending;
    Project& project = sending.project;
    CHECK_FALSE(project.track(sending.echo).mixer.solo_safe);
    const std::string before = project_document(project);
    CHECK_THAT(before, !ContainsSubstring("solo_safe"));

    project.set_solo_safe(sending.echo, true);
    CHECK(project.track(sending.echo).mixer.solo_safe);
    CHECK_FALSE(project.track(sending.room).mixer.solo_safe);
    CHECK(reopened(project).track(sending.echo).mixer.solo_safe);
    CHECK_FALSE(reopened(project).track(sending.room).mixer.solo_safe);
    CHECK(project.track(project.duplicate_track(sending.echo)).mixer.solo_safe);

    for (const TrackId track : {sending.kick, sending.drums}) {
        CHECK_THROWS_AS(project.set_solo_safe(track, true), std::invalid_argument);
    }
    CHECK_THROWS_AS(project.set_solo_safe(TrackId{999}, true), std::out_of_range);

    std::string document = before;
    const std::size_t at = document.find("\"solo\": false");
    REQUIRE(at != std::string::npos);
    document.insert(at, "\"solo_safe\": true, ");
    CHECK_THROWS_MATCHES(read_project_document(document, project.folder()), std::runtime_error,
                         MessageMatches(ContainsSubstring("only a Return is solo safe")));
}

TEST_CASE("A document holds the Sends that are not as they start", "[engine][SEND-2][PRJ-2]")
{
    Sending sending;
    Project& project = sending.project;
    CHECK_THAT(project_document(project), !ContainsSubstring("sends"));
    project.set_send_level(sending.snare, sending.echo, -9.0);
    project.set_send_pre_fader(sending.bass, sending.room, true);
    project.set_send_level(sending.room, sending.room, -20.0);
    const std::string document = project_document(project);
    const Project opened = reopened(project);
    CHECK(project_document(opened) == document);
    for (const Track& track : project.tracks()) {
        CAPTURE(track.name);
        CHECK(opened.track(track.id).sends == track.sends);
    }

    const auto refused = [&](const std::string& from, const std::string& to,
                             const std::string& because) {
        std::string changed = document;
        const std::size_t at = changed.find(from);
        REQUIRE(at != std::string::npos);
        changed.replace(at, from.size(), to);
        CHECK_THROWS_MATCHES(read_project_document(changed, project.folder()),
                             std::runtime_error,
                             MessageMatches(ContainsSubstring("line ")
                                            && ContainsSubstring(because)));
    };
    const auto id = [](TrackId track) { return std::to_string(static_cast<std::uint64_t>(track)); };
    const std::string to_echo = "\"to\": " + id(sending.echo);
    refused(to_echo, "\"to\": " + id(sending.kick), "a Send goes to a Return");
    refused(to_echo, "\"to\": 999", "a Send goes to a Return");
    refused(to_echo + ", \"level_db\": -9", to_echo + ", \"level_db\": 1", "at most 0 dB");
    refused("\"kind\": \"audio\"", "\"kind\": \"return\"", "the Returns come after the tracks");
}
