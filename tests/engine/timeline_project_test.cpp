// SPDX-License-Identifier: AGPL-3.0-or-later

// Clips on the Timeline in the Project and in its document (TLN-1 to TLN-4, PRJ-44 to
// PRJ-47). How they play is in timeline_playback_test.cpp.

#include "wav_writer.hpp"

#include <evenflow/engine/launch_mode.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;

// An Audio Track with a bar of audio in its first Slot, stretched and looping, and a MIDI
// Track with a bar of notes in its first.
struct Song {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId audio = project.add_audio_track("Audio");
    TrackId midi = project.add_midi_track("MIDI");
    ClipId loop{};
    ClipId notes{};

    Song()
    {
        const auto file =
            sources.write("loop.wav", float_wav_file(48000, {std::vector<float>(96'000, 0.25f)}));
        loop = project.import_audio_clip(audio, 0, file, true).id;
        notes = project.create_midi_clip(midi, 0).id;
        project.add_midi_note(notes, {.pitch = 60, .start = 0, .length = quarter, .velocity = 90});
    }
    [[nodiscard]] const std::vector<TimelineClip>& on(TrackId track) const
    {
        return project.track(track).timeline;
    }
};

} // namespace

TEST_CASE("Clips are put on the Timeline of a track of their kind", "[engine][TLN-1][TLN-2]")
{
    Song song;
    Project& project = song.project;
    project.set_clip_launch_mode(song.loop, LaunchMode::toggle);
    const ClipId second = project.copy_to_timeline(song.loop, song.audio, 4 * bar);
    const ClipId first = project.copy_to_timeline(song.loop, song.audio, bar);
    const ClipId note = project.copy_to_timeline(song.notes, song.midi, 0);

    // In order of position, each with an id of its own.
    REQUIRE(song.on(song.audio).size() == 2);
    CHECK(song.on(song.audio)[0].id() == first);
    CHECK(song.on(song.audio)[0].position == bar);
    CHECK(song.on(song.audio)[1].id() == second);
    CHECK(first != song.loop);
    // As long as one pass, and with the launch settings it had.
    CHECK(song.on(song.audio)[0].plays_for() == bar);
    CHECK(song.on(song.audio)[0].end(project.tempo()) == 2 * bar);
    CHECK(song.on(song.audio)[0].clip->launch_mode == LaunchMode::toggle);
    const auto place = project.find_clip(note);
    REQUIRE(place);
    CHECK(place->track == song.midi);
    REQUIRE(place->timeline != nullptr);
    CHECK(place->midi->notes.size() == 1);

    // An edit of one never changes the other.
    project.set_clip_name(first, "Verse");
    project.set_clip_gain_db(first, -6.0);
    project.set_clip_name(song.loop, "In the Grid");
    CHECK(project.find_clip(song.loop)->audio->gain_db == 0.0);
    CHECK(project.find_clip(first)->audio->name == "Verse");
    CHECK(project.find_clip(first)->audio->gain_db == -6.0);
    CHECK(project.find_clip(second)->audio->name == "loop");

    CHECK_THROWS_AS(project.copy_to_timeline(song.loop, song.midi, 0), IncompatibleSlot);
    CHECK_THROWS_AS(project.copy_to_timeline(song.notes, song.audio, 0), IncompatibleSlot);
    CHECK_THROWS_AS(project.copy_to_timeline(song.loop, project.add_group("Group"), 0),
                    IncompatibleSlot);
    CHECK_THROWS_AS(project.copy_to_timeline(song.loop, song.audio, -1), std::invalid_argument);
    CHECK_THROWS_AS(project.copy_to_timeline(song.loop, song.audio, 2 * bar - 1),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.copy_to_timeline(song.loop, song.audio, 1), std::invalid_argument);
    CHECK_THROWS_AS(project.copy_to_timeline(ClipId{999}, song.audio, 0), std::out_of_range);

    project.remove_clip(first);
    CHECK(song.on(song.audio).size() == 1);
    CHECK_FALSE(project.find_clip(first));
    CHECK(project.find_clip(song.loop));
}

TEST_CASE("A clip that loops is as long as it is made, another as what it plays",
          "[engine][TLN-3][TLN-4]")
{
    Song song;
    Project& project = song.project;
    const ClipId clip = project.copy_to_timeline(song.loop, song.audio, 0);
    const auto length = [&] { return song.on(song.audio)[0].plays_for(); };
    project.set_timeline_length(clip, 2 * bar + quarter);
    CHECK(length() == 2 * bar + quarter);
    CHECK_THROWS_AS(project.set_timeline_length(clip, 0), std::invalid_argument);
    CHECK_THROWS_AS(project.set_timeline_length(song.loop, bar), std::out_of_range);
    (void)project.copy_to_timeline(song.loop, song.audio, 3 * bar);
    CHECK_THROWS_AS(project.set_timeline_length(clip, 3 * bar + 1), std::invalid_argument);

    // Without its loop it is never longer than the part that plays, and with one again it
    // stays as long as it is.
    project.set_clip_loop(clip, false);
    CHECK(length() == bar);
    CHECK_THROWS_AS(project.set_timeline_length(clip, bar), std::invalid_argument);
    project.set_clip_tick_region(clip, quarter, 3 * quarter);
    CHECK(length() == 2 * quarter);
    project.set_clip_loop(clip, true);
    CHECK(length() == 2 * quarter);
    // A clip shorter than its loop is cut where it ends.
    project.set_timeline_length(clip, quarter);
    project.set_clip_loop(clip, false);
    CHECK(length() == quarter);

    // Without Stretch it is as long as the frames it plays, whatever the tempo.
    project.set_clip_tick_region(clip, 0, bar);
    project.set_clip_stretch(clip, false);
    project.set_clip_region(clip, 0, 48'000);
    CHECK_FALSE(song.on(song.audio)[0].by_ticks());
    CHECK(length() == 48'000);
    CHECK(song.on(song.audio)[0].end(Tempo::from_bpm(120.0)) == 2 * quarter);
    CHECK(song.on(song.audio)[0].end(Tempo::from_bpm(240.0)) == 4 * quarter);

    // The same for notes.
    const ClipId notes = project.copy_to_timeline(song.notes, song.midi, bar);
    project.set_timeline_length(notes, 8 * bar);
    CHECK(song.on(song.midi)[0].end(project.tempo()) == 9 * bar);
    project.set_midi_clip_loop(notes, false);
    CHECK(song.on(song.midi)[0].end(project.tempo()) == 2 * bar);
}

TEST_CASE("A Project with clips on the Timeline is saved, opened, undone and redone",
          "[engine][PRJ-44][PRJ-45][PRJ-46][TLN-2]")
{
    Song song;
    Project& project = song.project;
    const ProjectSnapshot before = project.snapshot();
    const ClipId clip = project.copy_to_timeline(song.loop, song.audio, 2 * bar);
    project.set_timeline_length(clip, 3 * bar + 7);
    const ClipId late = project.copy_to_timeline(song.loop, song.audio, 8 * bar);
    project.set_clip_loop(late, false);
    (void)project.copy_to_timeline(song.notes, song.midi, bar);
    const ProjectSnapshot after = project.snapshot(&before);

    const std::string document = project_document(project);
    CHECK(document.find("\"schema_version\": 1") != std::string::npos);
    save_project(project);
    const Project opened = open_project(song.folder.path());
    CHECK(project_document(opened) == document);
    CHECK(opened.track(song.audio).timeline.size() == 2);
    CHECK(opened.track(song.audio).timeline[0].length == 3 * bar + 7);
    // One copy of the file in memory, for the Slot and the Timeline (TLN-11).
    CHECK(opened.track(song.audio).timeline[1].clip->audio
          == opened.track(song.audio).slots[0].clip->audio);

    project.restore(before);
    CHECK(song.on(song.audio).empty());
    CHECK(project.snapshot() == before);
    project.restore(after);
    CHECK(project.snapshot() == after);
    CHECK_FALSE(after == before);
    CHECK(project_document(project) == document);

    // Moving nothing but one clip's name changes that clip's lines only.
    project.set_clip_name(late, "Late");
    const std::string renamed = project_document(project);
    const auto lines = [](const std::string& text) { return std::ranges::count(text, '\n'); };
    CHECK(lines(renamed) == lines(document));
    std::size_t different = 0;
    for (std::size_t a = 0, b = 0; a < document.size() && b < renamed.size();) {
        const auto end_a = document.find('\n', a);
        const auto end_b = renamed.find('\n', b);
        different += document.substr(a, end_a - a) != renamed.substr(b, end_b - b) ? 1U : 0U;
        a = end_a == std::string::npos ? document.size() : end_a + 1;
        b = end_b == std::string::npos ? renamed.size() : end_b + 1;
    }
    CHECK(different == 1);
}

TEST_CASE("Snapshots share the clips of the Timeline that an edit leaves alone",
          "[engine][PRJ-44]")
{
    Song song;
    Project& project = song.project;
    std::vector<ClipId> clips;
    for (int n = 0; n < 200; ++n) {
        clips.push_back(project.copy_to_timeline(song.loop, song.audio, n * bar));
    }
    const ProjectSnapshot first = project.snapshot();
    const ProjectSnapshot same = project.snapshot(&first);
    CHECK(same.bytes_beyond(first) < 4'000);
    project.set_clip_name(clips[100], "Changed");
    const ProjectSnapshot changed = project.snapshot(&same);
    CHECK(changed.bytes_beyond(same) < 10'000);
    CHECK_FALSE(changed == same);
    project.remove_clip(clips[0]);
    const ProjectSnapshot fewer = project.snapshot(&changed);
    CHECK(fewer.bytes_beyond(changed) < 10'000);
}

TEST_CASE("A document whose Timeline cannot be is refused, with the line", "[engine][PRJ-45]")
{
    Song song;
    (void)song.project.copy_to_timeline(song.loop, song.audio, bar);
    (void)song.project.copy_to_timeline(song.loop, song.audio, 2 * bar);
    const std::string document = project_document(song.project);
    const auto with = [&](const std::string& from, const std::string& to) {
        std::string changed = document;
        const auto at = changed.find(from);
        REQUIRE(at != std::string::npos);
        changed.replace(at, from.size(), to);
        return changed;
    };
    const std::string position = "\"position\": " + std::to_string(2 * bar);
    const std::string plays = "\"plays_for\": " + std::to_string(bar);
    CHECK_NOTHROW((void)read_project_document(document, song.folder.path()));
    CHECK_THROWS_AS((void)read_project_document(
                        with(position, "\"position\": " + std::to_string(bar)), song.folder.path()),
                    ProjectFileError);
    CHECK_THROWS_AS((void)read_project_document(with(plays, "\"plays_for\": 0"),
                                                song.folder.path()),
                    ProjectFileError);
}

TEST_CASE("A missing file used in a Slot and on the Timeline is linked in both at once",
          "[engine][TLN-9][TLN-11][PRJ-47][AUD-50]")
{
    Song song;
    const ClipId clip = song.project.copy_to_timeline(song.loop, song.audio, bar);
    save_project(song.project);
    const fs::path media = song.folder.path() / song.project.find_clip(clip)->audio->file;
    fs::rename(media, song.sources.path() / "moved.wav");

    Project opened = open_project(song.folder.path());
    REQUIRE(opened.offline_media().size() == 1);
    CHECK(opened.offline_media()[0].clips == std::vector{song.loop, clip});
    // It keeps its place and its length.
    CHECK(opened.find_clip(clip)->timeline->position == bar);
    CHECK(opened.find_clip(clip)->timeline->plays_for() == bar);
    CHECK(opened.relink_media(opened.offline_media()[0].file, song.sources.path() / "moved.wav")
          == 2);
    CHECK_FALSE(opened.find_clip(clip)->audio->offline());
    CHECK(opened.find_clip(clip)->audio->audio == opened.find_clip(song.loop)->audio->audio);
}

TEST_CASE("Save As and Collect take the files of the Timeline along", "[engine][PRJ-47]")
{
    Song song;
    const auto file = song.sources.write(
        "outside.wav", float_wav_file(48000, {std::vector<float>(4'800, 0.5f)}));
    const ClipId outside =
        song.project.import_audio_clip(song.audio, 1, file, true, MediaStorage::reference).id;
    const ClipId clip = song.project.copy_to_timeline(outside, song.audio, bar);
    const ClipId inside = song.project.copy_to_timeline(song.loop, song.audio, 4 * bar);
    // Only the Timeline has them now.
    song.project.remove_clip(outside);
    song.project.remove_clip(song.loop);
    CHECK(song.project.find_clip(clip)->audio->file.is_absolute());
    CHECK(song.project.collect_media() == 1);
    CHECK_FALSE(song.project.find_clip(clip)->audio->file.is_absolute());

    TempFolder elsewhere;
    save_project_as(song.project, elsewhere.path() / "Copy");
    const Project opened = open_project(elsewhere.path() / "Copy");
    CHECK_FALSE(opened.find_clip(clip)->audio->offline());
    CHECK_FALSE(opened.find_clip(inside)->audio->offline());
}

TEST_CASE("A copied Group has copies of its clips on the Timeline, with ids of their own",
          "[engine][PRJ-47][GRP-1]")
{
    Song song;
    Project& project = song.project;
    const ClipId clip = project.copy_to_timeline(song.loop, song.audio, bar);
    const TrackId group = project.group_tracks({song.audio}, "Group");
    const std::size_t before = project.tracks().size();
    (void)project.paste_tracks(project, {group}, std::nullopt);
    REQUIRE(project.tracks().size() == before + 2);
    std::vector<ClipId> found;
    for (const Track& track : project.tracks()) {
        for (const TimelineClip& placed : track.timeline) {
            CHECK(placed.position == bar);
            found.push_back(placed.id());
        }
    }
    REQUIRE(found.size() == 2);
    CHECK(found[0] != found[1]);
    CHECK(std::ranges::count(found, clip) == 1);
}
