// SPDX-License-Identifier: AGPL-3.0-or-later

// Where a track's audio goes, as the Project holds it, saves it and takes it back
// (TRK-20, TRK-22, GRP-4). How it plays is in tests/engine/track_output_playback_test.cpp.

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <stdexcept>
#include <string>

using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;

namespace {

Project reopened(const Project& project)
{
    return read_project_document(project_document(project), project.folder());
}

// kick, Drums {snare}, echo (a Return)
struct Tracks {
    Project project{std::filesystem::temp_directory_path(), 2};
    TrackId kick = project.add_audio_track("kick");
    TrackId drums = project.add_group("Drums");
    TrackId snare = project.add_midi_track("snare");
    TrackId echo = project.add_return("echo");

    Tracks() { project.set_track_group(snare, drums); }
};

} // namespace

TEST_CASE("A track goes to Main or its Group unless it is given another output",
          "[engine][TRK-20][TRK-22][PRJ-2]")
{
    Tracks tracks;
    Project& project = tracks.project;
    for (const Track& track : project.tracks()) {
        CHECK(track.audio_output == AudioOutput{});
        CHECK(track.audio_output.kind == AudioOutput::Kind::main_or_group);
    }
    const std::string before = project_document(project);
    CHECK_THAT(before, !ContainsSubstring("audio_output"));

    // Every kind of track may have one; a name the device does not have is kept.
    project.set_track_output(tracks.kick, AudioOutput::to_hardware("Out 3"));
    project.set_track_output(tracks.snare, AudioOutput::sends_only());
    project.set_track_output(tracks.drums, AudioOutput::to_hardware("Phones"));
    project.set_track_output(tracks.echo, AudioOutput::to_hardware("Out 3"));
    CHECK(project.track(tracks.kick).audio_output.kind == AudioOutput::Kind::hardware);
    CHECK(project.track(tracks.kick).audio_output.hardware == "Out 3");
    CHECK(project.track(tracks.snare).audio_output.kind == AudioOutput::Kind::sends_only);
    const Project opened = reopened(project);
    for (const Track& track : project.tracks()) {
        CHECK(opened.track(track.id).audio_output == track.audio_output);
    }
    CHECK(project_document(opened) == project_document(project));
    const TrackId copy = project.duplicate_track(tracks.kick);
    CHECK(project.track(copy).audio_output == AudioOutput::to_hardware("Out 3"));
    project.remove_track(copy);

    for (const TrackId track : {tracks.kick, tracks.drums, tracks.snare, tracks.echo}) {
        project.set_track_output(track, {});
    }
    CHECK_THAT(project_document(project), !ContainsSubstring("audio_output"));

    CHECK_THROWS_AS(project.set_track_output(tracks.kick, AudioOutput::to_hardware("")),
                    std::invalid_argument);
    CHECK(project.track(tracks.kick).audio_output == AudioOutput{});
    CHECK_THROWS_AS(project.set_track_output(TrackId{999}, {}), std::out_of_range);
}

TEST_CASE("A track moved into or out of a Group keeps the output it was given",
          "[engine][GRP-4][TRK-20]")
{
    Tracks tracks;
    Project& project = tracks.project;
    project.set_track_output(tracks.kick, AudioOutput::to_hardware("Out 3"));
    project.set_track_group(tracks.kick, tracks.drums);
    CHECK(project.track(tracks.kick).audio_output == AudioOutput::to_hardware("Out 3"));
    project.set_track_group(tracks.kick, std::nullopt);
    CHECK(project.track(tracks.kick).audio_output == AudioOutput::to_hardware("Out 3"));
    // One left to go where it is goes on doing so.
    project.set_track_group(tracks.snare, std::nullopt);
    CHECK(project.track(tracks.snare).audio_output == AudioOutput{});
}

TEST_CASE("Undo puts a track's output back", "[engine][TRK-20][PRJ-30]")
{
    Tracks tracks;
    Project& project = tracks.project;
    const ProjectSnapshot before = project.snapshot();
    project.set_track_output(tracks.kick, AudioOutput::sends_only());
    const ProjectSnapshot after = project.snapshot(&before);
    project.restore(before);
    CHECK(project.track(tracks.kick).audio_output == AudioOutput{});
    project.restore(after);
    CHECK(project.track(tracks.kick).audio_output == AudioOutput::sends_only());
}

TEST_CASE("A document with an output that makes no sense is refused", "[engine][TRK-20]")
{
    Tracks tracks;
    Project& project = tracks.project;
    project.set_track_output(tracks.kick, AudioOutput::to_hardware("Out 3"));
    const std::string document = project_document(project);
    const std::string written = R"("audio_output": {"to": "hardware", "name": "Out 3"})";
    const std::size_t at = document.find(written);
    REQUIRE(at != std::string::npos);
    const auto with = [&](const std::string& output) {
        std::string changed = document;
        changed.replace(at, written.size(), "\"audio_output\": " + output);
        return changed;
    };
    CHECK_THROWS_MATCHES(read_project_document(with(R"({"to": "speakers"})"), project.folder()),
                         std::runtime_error,
                         MessageMatches(ContainsSubstring("\"hardware\" or \"sends_only\"")));
    CHECK_THROWS_MATCHES(
        read_project_document(with(R"({"to": "hardware", "name": ""})"), project.folder()),
        std::runtime_error, MessageMatches(ContainsSubstring("names a hardware output")));
    CHECK(reopened(project).track(tracks.kick).audio_output == AudioOutput::to_hardware("Out 3"));
    CHECK(read_project_document(with(R"({"to": "sends_only"})"), project.folder())
              .track(tracks.kick)
              .audio_output
          == AudioOutput::sends_only());
}
