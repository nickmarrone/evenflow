// SPDX-License-Identifier: AGPL-3.0-or-later

// Groups as the Project holds them, saves them and takes them back (GRP-1,
// GRP-3). How they play is in tests/engine/group_playback_test.cpp.

#include "../support/arrange.hpp"
#include "reopened.hpp"
#include "wav_writer.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using evenflow::test::mappings_of;

namespace {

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

Project new_project()
{
    return Project(std::filesystem::temp_directory_path(), 2);
}

// The tracks in order, each after as many dots as there are Groups around it.
std::vector<std::string> outline(const Project& project)
{
    std::vector<std::string> lines;
    for (const Track& track : project.tracks()) {
        std::string line = track.name;
        for (std::optional<TrackId> group = track.group; group;
             group = project.track(*group).group) {
            line.insert(line.begin(), '.');
        }
        lines.push_back(line);
    }
    return lines;
}

using Outline = std::vector<std::string>;
using evenflow::test::set_track_group;
using evenflow::test::reopened;

// kick, Drums {snare, Hats {hat}}, bass
struct Nested {
    Project project = new_project();
    TrackId kick = project.add_audio_track("kick");
    TrackId drums = project.add_group("Drums");
    TrackId snare = project.add_audio_track("snare");
    TrackId hats = project.add_group("Hats");
    TrackId hat = project.add_midi_track("hat");
    TrackId bass = project.add_midi_track("bass");

    Nested()
    {
        set_track_group(project, snare, drums);
        set_track_group(project, hats, drums);
        set_track_group(project, hat, hats);
    }
};

} // namespace

TEST_CASE("A Group holds tracks and other Groups, right after it", "[engine][GRP-1]")
{
    Nested nested;
    Project& project = nested.project;
    CHECK(project.track(nested.drums).kind == TrackKind::group);
    CHECK_FALSE(project.track(nested.drums).group);
    CHECK(project.track(nested.hat).group == nested.hats);
    CHECK(outline(project) == Outline{"kick", "Drums", ".snare", ".Hats", "..hat", "bass"});
    CHECK(project.track_end(0) == 1);
    CHECK(project.track_end(1) == 5);
    CHECK(project.track_end(3) == 5);
    CHECK(project.track_end(5) == 6);

    SECTION("one put into a Group is the last in it")
    {
        set_track_group(project, nested.kick, nested.drums);
        CHECK(outline(project) == Outline{"Drums", ".snare", ".Hats", "..hat", ".kick", "bass"});
        set_track_group(project, nested.bass, nested.hats);
        CHECK(outline(project) == Outline{"Drums", ".snare", ".Hats", "..hat", "..bass", ".kick"});
    }
    SECTION("one taken out stands after what it was in")
    {
        set_track_group(project, nested.hat, std::nullopt);
        CHECK(outline(project) == Outline{"kick", "Drums", ".snare", ".Hats", "hat", "bass"});
        set_track_group(project, nested.snare, std::nullopt);
        CHECK(outline(project) == Outline{"kick", "Drums", ".Hats", "snare", "hat", "bass"});
    }
    SECTION("a Group takes what it holds along")
    {
        set_track_group(project, nested.hats, std::nullopt);
        CHECK(outline(project) == Outline{"kick", "Drums", ".snare", "Hats", ".hat", "bass"});
        set_track_group(project, nested.drums, nested.hats);
        CHECK(outline(project) == Outline{"kick", "Hats", ".hat", ".Drums", "..snare", "bass"});
    }
    SECTION("where it is already, nothing changes")
    {
        const std::string before = project_document(project);
        set_track_group(project, nested.snare, nested.drums);
        set_track_group(project, nested.kick, std::nullopt);
        CHECK(project_document(project) == before);
    }
    SECTION("only a Group holds tracks, and none itself")
    {
        const std::string before = project_document(project);
        CHECK_THROWS_AS(set_track_group(project, nested.hat, nested.kick), std::invalid_argument);
        CHECK_THROWS_AS(set_track_group(project, nested.drums, nested.drums),
                        std::invalid_argument);
        CHECK_THROWS_AS(set_track_group(project, nested.drums, nested.hats), std::invalid_argument);
        CHECK_THROWS_AS(set_track_group(project, nested.kick, main_track), std::out_of_range);
        CHECK_THROWS_AS(set_track_group(project, main_track, nested.drums), std::out_of_range);
        CHECK(project_document(project) == before);
    }
}

TEST_CASE("Moving a track keeps it in its Group, and what it holds with it", "[engine][GRP-1]")
{
    Nested nested;
    Project& project = nested.project;
    SECTION("a Group moves with its tracks")
    {
        project.move_track(nested.drums, 0);
        CHECK(outline(project) == Outline{"Drums", ".snare", ".Hats", "..hat", "kick", "bass"});
        project.move_track(nested.drums, 99);
        CHECK(outline(project) == Outline{"kick", "bass", "Drums", ".snare", ".Hats", "..hat"});
    }
    SECTION("past a Group, not into it")
    {
        // To where one of its tracks is.
        project.move_track(nested.kick, 2);
        CHECK(outline(project) == Outline{"Drums", ".snare", ".Hats", "..hat", "kick", "bass"});
        project.move_track(nested.bass, 1);
        CHECK(outline(project) == Outline{"bass", "Drums", ".snare", ".Hats", "..hat", "kick"});
    }
    SECTION("within its Group, not out of it")
    {
        project.move_track(nested.hats, 0);
        CHECK(outline(project) == Outline{"kick", "Drums", ".Hats", "..hat", ".snare", "bass"});
        project.move_track(nested.hats, 99);
        CHECK(outline(project) == Outline{"kick", "Drums", ".snare", ".Hats", "..hat", "bass"});
        project.move_track(nested.hat, 0);
        CHECK(outline(project) == Outline{"kick", "Drums", ".snare", ".Hats", "..hat", "bass"});
    }
    SECTION("not to a place within itself")
    {
        const std::string before = project_document(project);
        project.move_track(nested.drums, 3);
        CHECK(project_document(project) == before);
    }
}

TEST_CASE("Tracks are put into a new Group where the first of them was", "[engine][GRP-2]")
{
    Nested nested;
    Project& project = nested.project;

    SECTION("at the top, with a Group among them")
    {
        const TrackId group =
            project.group_tracks({nested.bass, nested.hat, nested.drums}, "Rhythm");
        CHECK(project.track(group).kind == TrackKind::group);
        CHECK(outline(project)
              == Outline{"kick", "Rhythm", ".Drums", "..snare", "..Hats", "...hat", ".bass"});
    }
    SECTION("within a Group, with one from outside")
    {
        (void)project.group_tracks({nested.hat, nested.bass}, "Both");
        CHECK(outline(project)
              == Outline{"kick", "Drums", ".snare", ".Hats", "..Both", "...hat", "...bass"});
    }
    SECTION("one alone")
    {
        (void)project.group_tracks({nested.snare}, "One");
        CHECK(outline(project)
              == Outline{"kick", "Drums", ".One", "..snare", ".Hats", "..hat", "bass"});
    }
    SECTION("some apart from each other")
    {
        (void)project.group_tracks({nested.bass, nested.kick}, "Low");
        CHECK(outline(project)
              == Outline{"Low", ".kick", ".bass", "Drums", ".snare", ".Hats", "..hat"});
    }
    CHECK_THROWS_AS(project.group_tracks({}, "None"), std::invalid_argument);
    CHECK_THROWS_AS(project.group_tracks({TrackId{9999}}, "None"), std::out_of_range);
    CHECK(project_document(reopened(project)) == project_document(project));
}

TEST_CASE("Ungrouping puts the tracks back in the Group's place", "[engine][GRP-2]")
{
    Nested nested;
    Project& project = nested.project;
    const ModulatorId lfo = project.add_lfo(nested.drums);
    (void)project.add_offset(lfo, TrackVolumeDestination{nested.bass}, 0.5);

    SECTION("an outer one")
    {
        project.ungroup(nested.drums);
        CHECK(outline(project) == Outline{"kick", "snare", "Hats", ".hat", "bass"});
        CHECK(mappings_of(project).empty()); // its Modulators went with it
    }
    SECTION("an inner one")
    {
        project.ungroup(nested.hats);
        CHECK(outline(project) == Outline{"kick", "Drums", ".snare", ".hat", "bass"});
        CHECK(mappings_of(project).size() == 1);
    }
    SECTION("what was grouped, as it was")
    {
        const auto before = outline(project);
        project.ungroup(project.group_tracks({nested.snare, nested.hats}, "Again"));
        CHECK(outline(project) == before);
    }
    CHECK_THROWS_AS(project.ungroup(nested.bass), std::invalid_argument);
    CHECK(project_document(reopened(project)) == project_document(project));
}

TEST_CASE("Tracks are placed in a Group and out of it", "[engine][GRP-1][GRP-2]")
{
    Nested nested;
    Project& project = nested.project;

    SECTION("before one of those in a Group")
    {
        project.place_tracks({nested.bass, nested.kick}, nested.drums, nested.hats);
        CHECK(outline(project)
              == Outline{"Drums", ".snare", ".kick", ".bass", ".Hats", "..hat"});
    }
    SECTION("at the end of a Group")
    {
        project.place_tracks({nested.kick, nested.snare}, nested.hats, std::nullopt);
        CHECK(outline(project)
              == Outline{"Drums", ".Hats", "..hat", "..kick", "..snare", "bass"});
    }
    SECTION("out of a Group, at the start and at the end")
    {
        project.place_tracks({nested.hats}, std::nullopt, nested.kick);
        CHECK(outline(project) == Outline{"Hats", ".hat", "kick", "Drums", ".snare", "bass"});
        project.place_tracks({nested.hat, nested.snare}, std::nullopt, std::nullopt);
        CHECK(outline(project) == Outline{"Hats", "kick", "Drums", "bass", "hat", "snare"});
    }
    SECTION("before one that moves too")
    {
        project.place_tracks({nested.kick, nested.drums}, std::nullopt, nested.drums);
        CHECK(outline(project)
              == Outline{"kick", "Drums", ".snare", ".Hats", "..hat", "bass"});
        project.place_tracks({nested.drums, nested.bass}, std::nullopt, nested.kick);
        CHECK(outline(project)
              == Outline{"Drums", ".snare", ".Hats", "..hat", "bass", "kick"});
    }
    SECTION("nowhere, when that makes no sense")
    {
        const std::string before = project_document(project);
        CHECK_THROWS_AS(project.place_tracks({nested.drums}, nested.hats, std::nullopt),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.place_tracks({nested.kick}, nested.bass, std::nullopt),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.place_tracks({nested.kick}, nested.drums, nested.hat),
                        std::invalid_argument);
        CHECK(project_document(project) == before);
    }
    CHECK(project_document(reopened(project)) == project_document(project));
}

TEST_CASE("Deleting a Group deletes what it holds", "[engine][GRP-2]")
{
    Nested nested;
    Project& project = nested.project;
    const ModulatorId lfo = project.add_lfo(nested.kick);
    (void)project.add_offset(lfo, TrackVolumeDestination{nested.hat}, 0.5);
    (void)project.add_offset(lfo, TrackVolumeDestination{nested.bass}, 0.5);
    project.remove_track(nested.drums);
    CHECK(outline(project) == Outline{"kick", "bass"});
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].destination
          == ModulationDestination{TrackVolumeDestination{nested.bass}});
}

TEST_CASE("Duplicating a Group copies what it holds and the mappings among it", "[engine][GRP-7]")
{
    Nested nested;
    Project& project = nested.project;
    const ModulatorId inner = project.add_lfo(nested.snare);
    const ModulatorId outer = project.add_lfo(nested.kick);
    const DeviceId effect = project.add_plugin_effect(nested.hats, plugin("comp"));
    (void)project.add_offset(inner, TrackPanDestination{nested.hat}, 0.5);
    (void)project.add_offset(outer, PluginParameterDestination{effect, 1}, 0.25);
    (void)project.add_offset(inner, TrackPanDestination{nested.bass}, 0.75); // stays alone
    project.set_track_solo(nested.hat, true);

    const TrackId copy = project.duplicate_track(nested.drums);
    CHECK(outline(project)
          == Outline{"kick", "Drums", ".snare", ".Hats", "..hat", "Drums copy", ".snare", ".Hats",
                     "..hat", "bass"});
    CHECK(project.tracks()[5].id == copy);
    const Track& snare = project.tracks()[6];
    const Track& hats = project.tracks()[7];
    const Track& hat = project.tracks()[8];
    CHECK_FALSE(hat.mixer.solo);
    REQUIRE(snare.modulators.size() == 1);
    REQUIRE(hats.devices.size() == 1);
    CHECK(snare.modulators[0].id != inner);
    REQUIRE(mappings_of(project).size() == 5);
    const ModulationAmount within = mappings_of(project)[3];
    CHECK(within.source == ModulationSource{snare.modulators[0].id});
    CHECK(within.destination == ModulationDestination{TrackPanDestination{hat.id}});
    const ModulationAmount into = mappings_of(project)[4];
    CHECK(into.source == ModulationSource{outer});
    CHECK(into.destination
          == ModulationDestination{PluginParameterDestination{id_of(hats.devices[0]), 1}});
    CHECK(project_document(reopened(project)) == project_document(project));

    SECTION("one track in a Group is copied into it")
    {
        (void)project.duplicate_track(nested.snare);
        CHECK(project.tracks()[3].name == "snare copy");
        CHECK(project.tracks()[3].group == nested.drums);
    }
}

TEST_CASE("A Group has a strip, audio effects and Modulators, and no Instrument, input or clips",
          "[engine][GRP-3]")
{
    const evenflow::test::TempFolder sources;
    Nested nested;
    Project& project = nested.project;
    const TrackId group = nested.drums;
    project.set_track_volume(group, -6.0);
    project.set_track_pan(group, 0.5);
    project.set_track_mute(group, true);
    const DeviceId effect = project.add_plugin_effect(group, plugin("comp"));
    const ModulatorId lfo = project.add_lfo(group);
    (void)project.add_offset(lfo, TrackVolumeDestination{group}, 0.5);
    (void)project.add_offset(lfo, PluginParameterDestination{effect, 3}, 0.5);
    CHECK(mappings_of(project).size() == 2);

    const std::string before = project_document(project);
    CHECK_THROWS_AS(project.set_instrument(group, plugin("synth", "instrument")),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(group, PitchGateDevice{}), std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(group, CvLevelDevice{}), std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(group, ClockDevice{}), std::invalid_argument);
    const auto file =
        sources.write("a.wav", evenflow::test::float_wav_file(48000, {{0.5f, 0.25f}}));
    CHECK_THROWS_AS(project.import_audio_clip(group, 0, file), IncompatibleSlot);
    CHECK_THROWS_AS(project.create_midi_clip(group, 0), IncompatibleSlot);
    CHECK_THROWS_AS(project.set_track_midi_output(group, MidiOutputTarget{.port = "synth"}),
                    IncompatibleSlot);
    CHECK_THROWS_AS(project.set_track_midi_input(group, MidiInputSource{}), IncompatibleSlot);
    CHECK(project_document(project) == before);
}

TEST_CASE("A Project with Groups saves and reopens identically", "[engine][GRP-1][PRJ-2]")
{
    Nested nested;
    Project& project = nested.project;
    (void)project.add_plugin_effect(nested.hats, plugin("comp"));
    (void)project.add_lfo(nested.drums);
    project.set_track_volume(nested.drums, -3.0);
    const std::string document = project_document(project);
    const Project opened = reopened(project);
    CHECK(outline(opened) == outline(project));
    CHECK(opened.track(nested.drums).kind == TrackKind::group);
    CHECK(project_document(opened) == document);
    // A snapshot brings them back too.
    const ProjectSnapshot snapshot = project.snapshot();
    project.remove_track(nested.drums);
    project.restore(snapshot);
    CHECK(project_document(project) == document);
}

TEST_CASE("A folded Group hides what it holds, and stays folded in the document",
          "[engine][GRP-5][PRJ-2]")
{
    Nested nested;
    Project& project = nested.project;
    using Shown = std::vector<std::size_t>;
    CHECK(project.shown_tracks() == Shown{0, 1, 2, 3, 4, 5});
    const std::string unfolded = project_document(project);
    const ProjectSnapshot snapshot = project.snapshot();

    project.set_folded(nested.hats, true);
    CHECK(project.is_folded(nested.hats));
    CHECK(project.shown_tracks() == Shown{0, 1, 2, 3, 5});
    project.set_folded(nested.drums, true);
    CHECK(project.shown_tracks() == Shown{0, 1, 5});

    // It is how the Project is looked at: undo leaves it alone.
    CHECK(project.snapshot() == snapshot);
    project.remove_track(nested.drums);
    CHECK(project.shown_tracks() == Shown{0, 1});
    project.restore(snapshot);
    CHECK(project.shown_tracks() == Shown{0, 1, 5});

    const Project opened = reopened(project);
    CHECK(opened.is_folded(nested.hats));
    CHECK(opened.shown_tracks() == Shown{0, 1, 5});
    CHECK(project_document(opened) == project_document(project));

    // The copy of a folded Group is folded as it is, and so is one in it.
    const TrackId copy = project.duplicate_track(nested.drums);
    CHECK(project.shown_tracks() == Shown{0, 1, 5, 9});
    project.set_folded(copy, false);
    CHECK(project.shown_tracks() == Shown{0, 1, 5, 6, 7, 9});
    project.remove_track(copy);

    project.set_folded(nested.drums, false);
    project.set_folded(nested.hats, false);
    CHECK_FALSE(project.is_folded(nested.drums));
    CHECK_THAT(project_document(project), !ContainsSubstring("folded"));

    CHECK_THROWS_AS(project.set_folded(nested.kick, true), std::invalid_argument);
    CHECK_THROWS_AS(project.set_folded(TrackId{999}, true), std::out_of_range);
    std::string document = unfolded;
    const std::size_t at = document.find("\"name\": \"kick\"");
    REQUIRE(at != std::string::npos);
    document.insert(at, "\"folded\": true, ");
    CHECK_THROWS_MATCHES(read_project_document(document, project.folder()), std::runtime_error,
                         MessageMatches(ContainsSubstring("line ")
                                        && ContainsSubstring("only a Group is folded")));
}

TEST_CASE("A document whose Groups make no sense is refused, naming the line", "[engine][GRP-1]")
{
    Nested nested;
    const std::string document = project_document(nested.project);
    const auto id = [](TrackId track) { return std::to_string(static_cast<std::uint64_t>(track)); };
    const auto with = [&](TrackId track, const std::string& group) {
        std::string changed = document;
        const std::size_t at = changed.find("\"id\": " + id(track));
        REQUIRE(at != std::string::npos);
        const std::size_t key = changed.find("\"group\": ", at);
        REQUIRE(key != std::string::npos);
        const std::size_t value = key + std::string("\"group\": ").size();
        return changed.replace(value, changed.find_first_of(",\n", value) - value, group);
    };
    const auto refused = [&](const std::string& text, const std::string& because) {
        CHECK_THROWS_MATCHES(read_project_document(text, nested.project.folder()),
                             std::runtime_error,
                             MessageMatches(ContainsSubstring("line ")
                                            && ContainsSubstring(because)));
    };
    CHECK(with(nested.hat, id(nested.hats)) == document);
    const std::string apart = "a track stands in its Group";
    refused(with(nested.hat, "999"), apart);
    refused(with(nested.hat, id(nested.kick)), apart);
    refused(with(nested.hat, id(nested.hat)), apart);
    refused(with(nested.snare, id(nested.hats)), apart);

    std::string clips = document;
    const std::size_t at = clips.find("\"id\": " + id(nested.drums));
    const std::size_t list = clips.find("\"clips\": []", at);
    REQUIRE(list != std::string::npos);
    clips.replace(list, 11, "\"clips\": [{\"scene\": 1}]");
    refused(clips, "a Group has no clips");
}
